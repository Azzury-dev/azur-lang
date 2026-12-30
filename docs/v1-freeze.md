# What v1 freezes

v1.0 was published on 28 December 2026. Since then, a program that compiles must continue to
compile and to give the same result. So what is listed here can no longer be removed or changed.
Adding remains possible, if no existing program changes its meaning.

Only a new major version, 2.0, can break this rule.

## Frozen

1. **Keywords**: `and as break continue do else elseif end ensures enum export extern false for
   function if import in local match nil not or pcall requires return then true type weak while`,
   and those reserved for later: `const repeat until`. Those that Lua does not have can
   name a field.
2. **Files**: `.azr`, one `main` function, only declarations outside of the functions.
3. **Types**: `int` (64 bits), `float` (64 bits), `bool`, `string` (bytes), `T?`, `{T}`,
   `{[K]: V}` with `string` or `int` keys, `type Name = { ... }`, `(A, B) -> C`, `any`, and for C
   `c_int`, `c_string`, `c_pointer`.
4. **Conversions**: none by itself, except `T` to `T?`, and to and from `any`.
5. **Operators** and their precedence: those of Lua, without `^` nor the bit operations. `/` gives a
   `float`, `//` and `%` round down, an overflow of an `int` stops the program, even with
   `--release`.
6. **Arrays**: from 1, an index outside stops the program. `t[#t + 1] = v` adds.
7. **Dictionaries**: insertion order, `nil` if the key is absent, `#d` counts.
8. **`nil`**: only in a `T?` or an `any`, known by the tests on a variable. `x or value`.
   `==` between a `T?` and a `T`.
9. **Functions**: written types, one result, closures that share their variables, methods
   `function Type.name(self: Type)`, last `T?` and `any` parameters optional.
10. **Loops**: `for i = a, b, step`, `pairs`, `ipairs`, `while`, `break`, `continue`.
11. **Texts**: `"..."`, `` `{value}` ``, the escapes `\n \t \r \" \\ \` \{`, `--` for comments.
12. **`+= -= *= ..=`**.
13. **Errors**: `error(text)`, the form `local ok, result, message = pcall(f, ...)`, the list of the
    errors that it catches, `requires`, `ensures`, `result`, and `--release` which removes them.
14. **Modules**: `import "path" as name`, `export`, `"std/"` and `"pkg/"` reserved.
15. **Memory**: freed as soon as nothing refers to it, `weak` for the cycles.
16. **Library**: the names, parameters and results of the prelude and of `std/json`, `file`, `math`,
    `time`, `coroutine`, `http`, `websocket`. The text of the messages is not frozen, nor
    `http.header_lines` and `http.check_url`, which only exist for `std/websocket`.
17. **Tools**: the commands of `azur`, the format 1 of `azur.toml` and `azur.lock`, the fields of
    `azur check --json`, and the meaning of each error code.

Not frozen: the text of the errors, the speed, the LLVM code, `--tree`, `--llvm`, and what
`azur fmt` does with the spaces.

## Decided before v1

Each of these would have broken programs, or been impossible, after v1.

1. **Names added to the prelude after v1.** Done in `v1.0-rc2` and `v1.0-rc3`: a file can redefine
   a function or a method of Azur, and a variable can have the name of a function of Azur. Two cases
   remain where a new name breaks a program: an exported method with the name of a new method
   (E0188), and a module imported under the name of a new function of `builtin_names` in
   `checker.c` (E0106). So after v1, write new functions in the prelude, and choose the names of
   new methods with care.
2. **Reserved words.** Done in `v1.0-rc4`: `match`, `enum`, `const`, `repeat` and `until` are refused
   (E0037). `match` and `enum` have a meaning since v1.3. `goto` stays an ordinary name: Azur will never have it.
3. **Tables of options.** Done in `v1.0-rc4` for `http.request` and `websocket.connect`. A new option
   is a new `T?` field: no program breaks. The other functions of `std/` and of the discord
   package have at most one optional parameter. `http.get` and `http.post` stay short forms: what
   they cannot do is for `http.request`.
4. **`t:find(v)` and `s:find(text)`** give a position, and stay so. A search with a function, if it
   comes after v1, will be called `t:find_if(test)`. Nothing to change now: only the name is decided.
5. **Same key twice in JSON.** Done in `v1.0-rc4`: `json.encode` calls `error` if a table has the keys
   `7` and `"7"`.
6. **An empty table in JSON** still gives `[]`, never `{}`. Not changed: an empty `any` table does
   not know whether it is an array or an object, and marking it would change the runtime,
   `json.decode` and the language. After v1, a second parameter of `json.encode` can add
   the choice without breaking anything.
7. **A field of an exported `type`** cannot be added without breaking the programs that create this
   table, unless it is a `T?`. The rule is written in `docs/packages.md`, and also holds for the
   types of `std/`. No default values: that is a new part of the language, possible after v1.

## To add after v1

Not done before v1: these only accept programs that are refused today, so they can wait without
breaking anything. The order comes from the third round of
`docs/ai-test.md`.

1. **`==` between two `T?`**, equal if both are `nil`. Between a `T?` and a `T`, it is done in
   `v1.0-rc2`.
2. **`t:add(v)`**, in place of `t[#t + 1] = v`, asked by three AIs out of four. 74 lines in the 8 programs.
3. **`t:map(f)`, `t:slice(i, j)`, `t:copy()`, `d:copy()`**. `filter` exists, not these. `t:slice` is done in v1.4.
4. **`local x = if a then b else c`**, as in Luau. No choice expression today.
5. **`json.encode(player)`**: a struct or a typed array in an `any`, and back with a check.
6. **Variants**: a value that is one of several kinds, each with its fields. Today, a
   `kind: string` and `T?` fields, where a typing mistake is not seen. Done in v1.3: `enum` and `match`.
7. **`while true` without `break`** counted as never ending, so without a useless `return`.
8. **Testing a field**: `if p.weapon ~= nil then` without copying it first. Difficult: a call can
   change the field meanwhile.
9. **`type Rows = {{Value}}`**, another name for a type. Done in v1.3.
10. **Default values** for the parameters and the fields.
11. **`x or error("...")`**.
