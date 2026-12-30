# Azur for an AI that knows Lua

Azur is a typed Lua, compiled to a native binary. Everything not mentioned here works
as in Lua: `elseif`, `return` without a value, `==` between strings, tables shared by
reference, `and` and `or` that stop as early as possible. Check with
`azur check main.azr --json`, run with `azur run main.azr`, format with `azur fmt main.azr`.

## A complete program

```lua
type Player = { name: string, hp: int, weapon: string? }

local MAXIMUM = 100 -- Visible in the whole file.

function Player.heal(self: Player, amount: int)
  self.hp += amount
  if self.hp > MAXIMUM then
    self.hp = MAXIMUM
  end
end

function search(players: {Player}, name: string): Player?
  for i = 1, #players do
    if players[i].name == name then
      return players[i]
    end
  end
  return nil
end

function main()
  local players: {Player} = {}
  players[#players + 1] = { name = "Bob", hp = 50 } -- weapon is missing: it is nil.
  local bob = search(players, "Bob")
  if bob ~= nil then
    bob:heal(20)
    print(`{bob.name}: {bob.hp} HP`)
  end
end
```

## Rules

- The program starts with `function main()`, without parameter or result. Nothing
  runs outside functions. The order of functions is free.
- Every parameter and every result has a written type. A function returns at most one
  value: to return several, declare a `type`.
- `local x = 5` infers the type, which never changes afterwards. `local` is mandatory.
- Strings in double quotes only. Comments: `--` on one line.
- Types: `int`, `float`, `bool`, `string`, `T?` (T or nil), `{T}` (array, `{{T}}` for a
  grid), and tables declared by `type Name = { field: type }`, outside functions.
  `type Formula = ({[string]: float}) -> float` gives another name to any other type.
- A `local` outside functions can hold a table, but its computation cannot call a
  function of the same file, nor give one to a call.

## What differs from Lua

- **Numbers**: `int` and `float` never mix. `1` is an `int`, `1.0` a `float`. Convert
  with `float(n)` and `int(x)` (cuts toward zero).
  `/` gives a `float`. `//` and `%` need `int`s and round down:
  `-7 // 2` is `-4`. No `^`. `string(2.0)` gives `"2.0"`, `x:format(2)` gives 2 decimals.
- **Strings**: `` `Bob has {hp} HP` `` writes values in a text. `..` only joins `string`s. `<`
  compares two strings byte by byte.
  Escapes: `\n \t \r \" \\`, and `\{` in a text with values.
- **Conditions**: `if`, `while`, `and`, `or`, `not` need `bool`s. Write
  `if x ~= nil then`, not `if x then`. `a and b or c` is not a choice: use `if`.
- **`print`**: a single argument, `int`, `float`, `bool` or `string`.
- **`T?`**: test `nil` before use, in a variable. After `if x == nil then return end`,
  `x` is also a `T`: the compiler knows that `error` and `return` do not continue. For a
  default value: `x or 0`, on any `T?` except `bool?`. `x == 5` works too, and is
  `false` if `x` is `nil`, but does not make `x` a `T`. Two `T?` cannot be compared together. To
  test a field, copy it first:

```lua
type Node = { value: int, next: Node? }

function sum(start: Node?): int
  local total = 0
  local current = start
  while current ~= nil do
    total += current.value
    current = current.next
  end
  return total
end

function main()
  local n: Node = { value = 1, next = { value = 2 } }
  local next = n.next -- Copy, then test.
  if next ~= nil then
    print(next.value)
  end
  print(sum(n))
end
```

- **Tables**: `local p = { x = 1 }` is refused, write `local p: Point = { x = 1 }`. The type
  also comes from a parameter, a field or the function result. `{ 1, 2, 3 }` is
  understood alone.
- **Arrays**: from `1` to `#t`. Reading elsewhere stops the program: no `nil`. An empty
  array needs a type: `local t: {int} = {}`. You only add at
  element `#t + 1`: `t[#t + 1] = v`, never a `T?`, and `t[#t] = nil` removes the last one. In the middle:
  `t:insert(i, v)`, `t:remove(i)`.
- **Dictionaries**: `local d: {[string]: int} = {}`, keys `string` or `int`. A set is a
  `{[string]: bool}`, tested with `d[k] ~= nil`. `d[k]` is an
  `int?`: `local v = d[k]` then `if v ~= nil then`, or `d[k] = (d[k] or 0) + 1`. `d[k] = nil` removes, `#d` counts the keys.
  `d.name` does not exist: write `d["name"]`.
- **Iteration**: `for k, v in pairs(d) do`, in insertion order, without adding a key during
  it, and `for i, v in ipairs(t) do`. Write `_` for a value that is not used, as many times as you
  want.
- **`any`**: `local j: any = { name = "Bob", tags = { "a" } }`, then `j.name`, `j.tags[1]`. Put a
  value in a typed variable to use it: `local s: string = j.name` stops if the
  type is wrong. `local s = j.name or "?"` also gives a `string`. An `any` only takes simple values and
  tables written in place: not a `{string}` nor a `Player`. In both directions, copy element by
  element: `local list: any = {}`, then `for i, name in ipairs(names) do list[i] = name end`. `type(x)` gives `"int"`, `"float"`, `"string"`, `"bool"`, `"table"` or `"nil"`.
- **Contracts**, optional, between the signature and the body: `requires n > 0`, checked
  on entry, and `ensures result >= 0`, checked on return.
- **Modules**: `import "folder/player" as player` at the top of the file, path without `.azr` and
  relative to the file. Then `player.create()` and the type `player.Player`. The module marks
  `export` before `function` or `type`, also for methods: `export function Player.heal(self: Player)`,
  then `bob:heal()` works in every file. No variable or parameter may be named like a module
  or a function of the file; a field may. No
  `require`, no returned table. A package installed by `azur add user/repo` is imported with
  `import "pkg/name" as name`.
- **Cycles**: two tables that refer to each other are never freed. Write `weak parent: Node?`
  in the child's `type`: the field becomes `nil` when the parent dies.
- **Math**: `a:max(b)`, `a:min(b)`, `x:abs()`. The rest is in `std/math`, see below. For a C function:
  `extern "m" function cbrt(x: float): float`. Types: `c_int`, `c_string`, `c_pointer`.
- **Network**: `import "std/http" as http`, then `http.get(url).body`, `http.post(url, json.encode(data),
  { ["Content-Type"] = "application/json" }).status`. For the rest,
  `http.request(url, { method = "PUT", body = text, headers = h, timeout = 5.0 })`, all fields optional.
- **WebSocket**: `import "std/websocket" as websocket`, then
  `local socket = websocket.connect("wss://...")`, `socket:send(text)`, and `socket:receive(5.0)`,
  a `string?`: `nil` after 5 seconds without a message, or if `socket:is_open()` is false.
  Options: `websocket.connect(url, { headers = h, timeout = 5.0 })`.
- **Coroutines**: `import "std/coroutine" as coroutine`, then `coroutine.create(function() ... end)`,
  `coroutine.yield(value)`, `coroutine.status(co)`. `coroutine.resume(co, value)` returns the
  value alone, an `any`: no `ok` in front. An error goes through it, `pcall` catches it.
- **Loops**: `for i = 1, n do` and `for i = n, 1, -1 do`, with `int`s. Any step, never 0. `while`: after a
  `while true`, a function that returns a value still needs a `return`. `break`,
  `continue` and `return` are always last in their block. No `repeat`, no `goto`.
  `const`, `repeat` and `until` are reserved: never a name, except `const` for a field.
- **Enums**, outside functions: `enum Shape = { Circle(radius: float), Rect(w: float, h: float), Empty }`.
  Create: `Shape.Circle(2.0)`, `Shape.Empty` without parentheses. An enum can contain itself. Read the values
  with `match`, the only way: `match shape`, then `case Circle(r) then ...`, `case Rect(w, _) then ...`,
  `case Empty then ...`, and one `end` for the whole `match`. Every case must be there, or an `else` last.
  Never `case Shape.Circle(r)`. `match` only takes an enum, not an `int` nor a `string`: use `if`.
  `==` works if no case of the enum carries a value. `print(shape)` writes `Circle(2.0)`.
- **Shortcuts**: `+= -= *= ..=`.
- **Functions as values**: type `(int, string) -> bool`, `() -> ()` for nothing,
  `((int) -> int)?` for a function or `nil`. Closures and `local function f(n: int): int` work
  as in Lua. Where a function is expected, the types are optional: see below. Elsewhere, write
  those of the parameters. `print`
  itself is not a value. A variable captured and modified is never known as not `nil`: copy it first.
- **No** `local a, b = 1, 2`.
- **Errors**: `error("message")` takes a `string`. `pcall` is only written like this:
  `local ok, result, message = pcall(f, x, y)`, or `local ok, message = pcall(f, x, y)` if `f` returns
  nothing. `f` can be an anonymous function. `message` is exactly the text given to `error`,
  without file nor line. After `if ok then`, `result` is not `nil`. After `if not ok then`,
  `message` is not either. `pcall` also catches an `int` overflow, an integer division
  by zero and an out-of-bounds index, which otherwise stop the program.

```lua
function apply(numbers: {int}, change: (int) -> int)
  for i = 1, #numbers do
    numbers[i] = change(numbers[i])
  end
end

function counter(): () -> int
  local count = 0
  return function(): int
    count += 1
    return count
  end
end

function main()
  local numbers = { 1, 2, 3 }
  apply(numbers, function(n) return n * 10 end)
  local next = counter()
  print(`{numbers[3]} {next()} {next()}`)
end
```

## Provided functions

A file can write its own version of any of them, for itself only: `function char(n: int): string`,
or `function string.trim(self: string): string` without `export`. The other files keep the one of
Azur. A variable can also have one of these names: `local char = "a"`. It then hides the function until
the end of its block. But a variable cannot have the name of a function of the same file.

| Call | Result |
| --- | --- |
| `string(x)`, `int(x)`, `float(n)` | Conversions. `int` takes a `float`, `float` an `int` |
| `#s`, `#t` | Number of bytes, number of elements |
| `s:sub(i, j)`, `s:sub(i)` | As in Lua, never an out-of-bounds error. `s:sub(i, i)`: one letter |
| `s:find(text)` | Position or `nil` (`int?`). No patterns |
| `s:split(" ")` | `{string}`. Two separators in a row give an empty string `""`, and also one at the start or at the end |
| `texts:join(",")` | Joins a `{string}`, faster than `..` in a loop |
| `s:contains(x)`, `s:starts_with(x)`, `s:ends_with(x)` | `bool` |
| `s:trim()`, `s:upper()`, `s:lower()`, `s:replace(old, new)`, `s:rep(n)` | New `string` |
| `s:pad_left(8)`, `s:pad_right(8)`, `s:pad_left(2, "0")` | Completed to this length, to align |
| `x:format(2)` | `float` to `string` with 2 decimals |
| `t:sort()` | Sorts a `{int}`, `{float}` or `{string}` in place, gives nothing |
| `t:sort(function(a, b) return a.hp > b.hp end)` | Any array. Equal elements keep their order |
| `t:find(v)`, `t:contains(v)` | Position (`int?`), `bool` |
| `t:insert(i, v)`, `t:remove(i)`, `t:remove()` | `remove` gives the removed element, the last one by default |
| `t:filter(function(p) return p.hp > 0 end)` | New array |
| `t:slice(2, 4)`, `t:slice(2)`, `t:slice(-3)` | New array, with the positions of `s:sub`: here the elements 2 to 4, all from 2, the last 3 |
| `d:keys()` | `{K}`, to sort the keys: `local names = d:keys()` then `names:sort()` |
| `"a,b":split(",")` | A method can directly follow a text. A number needs parentheses: `(-3):abs()` |
| `char(65)` | `"A"`, the opposite of `s:byte(1)` |
| `s:byte(i)` | Value of the byte, `int?`: `nil` out of bounds |
| `s:to_int()`, `s:to_float()` | `int?`, `float?`, or `nil`. Spaces and sign allowed. `"1.5"` and `""` are not an `int` |
| `read_line()` | Next line without its line break, `string?`, `nil` at the end |
| `a:max(b)`, `a:min(b)`, `x:abs()` | On two `int`s or two `float`s |
| `read_lines()` | All the remaining lines, `{string}` |
| `program_args()` | Arguments of the program, `{string}` |

With an import at the top of the file, for example `import "std/json" as json`:

| Import | Functions |
| --- | --- |
| `std/json` | `json.decode(text)` gives an `any`, `json.encode({ name = p.name })` a `string`, with the keys in the order written. An empty table gives `[]` |
| `std/file` | `file.read(path)`, `file.write(path, text)`, `file.append(path, text)`, `file.exists(path)`, `file.is_folder(path)`, `file.list(path)`, `file.create_folder(path)`, `file.remove(path)`. A failure calls `error` |
| `std/math` | `math.floor(x)`, `math.ceil(x)`, `math.round(x)` give an `int`. `math.sqrt(x)`, `math.pow(x, y)`, `math.sin(x)`, `math.log(x)`..., `math.pi()` with its parentheses. `math.random(1, 6)`, `math.random_float()`, `math.seed(n)` |
| `std/os` | `os.exit(1)` stops the program with this exit code, 0 to 255. An `error` that nothing catches gives 1. `os.print_error("text")` is `print` on the error output |
| `std/terminal` | `terminal.read_key()` waits for a key, without Enter: `"a"`, `" "`, `"enter"`, `"escape"`, `"up"`, `"ctrl+a"`... It is a `string?`, `nil` at the end of an input that is not a terminal. `terminal.read_key(0.05)` waits at most 0.05 second, then gives `"timeout"`: for a game |
| `std/time` | `time.now()`, `time.clock()`, `time.sleep(0.5)`, `time.format(time.now(), "%Y-%m-%d")`. In `float` seconds |

```lua
function main()
  local counts: {[string]: int} = {}
  for i, line in ipairs(read_lines()) do
    for j, word in ipairs(line:trim():lower():split(" ")) do
      counts[word] = (counts[word] or 0) + 1
    end
  end
  local words = counts:keys()
  words:sort(function(a, b) return (counts[a] or 0) > (counts[b] or 0) end)
  for i, word in ipairs(words) do
    print(`{word:pad_right(10)} {counts[word] or 0}`)
  end
end
```
