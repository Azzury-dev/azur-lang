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

## In progress

v0.6. Done: `azur init`, `add`, `remove`, `install`, `update`, `import "pkg/..."`,
`docs/packages.md`. Next: review, then tag.

## To do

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
