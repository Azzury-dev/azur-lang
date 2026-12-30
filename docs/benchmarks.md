# Speed measurements

## Recursive fib(40)

Measured by Azzury on his machine, noted on 24 December 2026, with Azur v0.

| Program | Time | Compared to Azur |
| --- | --- | --- |
| C, `clang -O2` | 0.33 s | 1.7 times faster |
| C, `clang -O2 -ftrapv` | 0.56 s | same |
| **Azur** | **0.56 s** | |
| Node | 0.90 s | 1.6 times slower |
| Python | 9.59 s | 17 times slower |

`-ftrapv` tells clang to stop the program when a signed integer overflows,
as Azur does.

**Conclusion**: the gap with C comes from the overflow check. With
the same check, C takes the same time as Azur.

This measurement only covers function calls, additions, subtractions and
comparisons of `int`s.

## Comparative test, v0.2 then v0.2.1

Five programs from `benchmarks/`, written the same way in each language and printing
exactly the same results. Measured on 24 December 2026 on an AMD Ryzen 7
7735HS, with Python 3.14.10 and Node 26.15.1. Rust is not installed, so not measured.

Time: the best of 5 runs, startup included but not Azur's compilation.
Memory: the peak reached. Lines: without empty lines or comments.

| Program | Language | Time | Memory | Lines |
| --- | --- | --- | --- | --- |
| compute | Azur | 0.32 s | 1.7 MB | 48 |
| compute | Python | 8.24 s | 11.9 MB | 35 |
| compute | JavaScript | 1.55 s | 60.5 MB | 46 |
| strings | Azur | 0.55 s, then **0.22 s** | 2.2 MB | 26 |
| strings | Python | 0.98 s | 12.1 MB | 21 |
| strings | JavaScript | 0.37 s | 91.3 MB | 24 |
| structs | Azur | 0.13 s, then **0.10 s** | 3.2 MB | 52 |
| structs | Python | 1.65 s | 13.3 MB | 46 |
| structs | JavaScript | 0.09 s | 75.6 MB | 59 |
| arrays | Azur | 0.14 s | 14.5 MB | 81 |
| arrays | Python | 3.52 s | 55.1 MB | 54 |
| arrays | JavaScript | 0.32 s | 204.0 MB | 79 |
| mixed | Azur | 0.35 s, then **0.26 s** | 2.9 MB | 77 |
| mixed | Python | 2.82 s | 13.8 MB | 70 |
| mixed | JavaScript | 0.38 s | 71.4 MB | 88 |

- `compute`: Collatz sequences and the Mandelbrot set.
- `strings`: two million small strings, then a long string built by appending.
- `structs`: three million tree nodes created and freed, then 1000 balls.
- `arrays`: prime numbers, matrix product, quicksort.
- `mixed`: a game with players, objects, names and searches.

"Then" gives the v0.2.1 measurement. `compute` and `arrays` did not change.

**Speed**: Azur is 4 to 26 times faster than Python. Against JavaScript, it wins
on `compute` (4.8 times), `arrays` (2.3 times), `strings` (1.7 times) and `mixed` (1.5
times), and ties on `structs`.

**Why v0.2 lost on `strings` and `structs`**, measured with Callgrind:

| Cause | Fix in v0.2.1 |
| --- | --- |
| `string(n)` went through `snprintf`: 45% of the instructions of `strings` | Conversion written by hand, 15 lines |
| `a .. b .. c` created a string for nothing at each step | All the pieces are joined at once |
| A function call for each counter change | This code is written in LLVM, which copies it in place |

**What remains, not fixed**: `malloc` and `free` take most of
`structs`. Keeping freed small objects to reuse them was tried: 23% less
on `structs`, but 5% more on `strings` and `mixed`. Above all, Valgrind would no longer see
the use of an already freed object, and that is our best safety net. Likewise,
`text = text .. x` copies the whole string at each turn: avoiding it requires knowing that
nobody else holds this string. For a long string, filling an array then calling
`join` is much faster.

**Memory**: Azur uses from 1.7 to 14.5 MB. That is 4 to 7 times less than Python, and
14 to 41 times less than JavaScript, whose engine is already heavy when idle.

**Length**: Python is the shortest everywhere. In total, Azur is 284 lines, Python
226 and JavaScript 296. The `end`s and the written types explain most of the gap.

**Number of attempts by the AI**: see `docs/ai-test.md`.

**Since v0.2.1**: v0.3 changes none of these times by more than 1%, v0.4 none by
more than 3% (`arrays`). As soon as a `pcall` is written somewhere, each call is followed
by a test: `fib(40)`, which only makes calls, goes from 0.33 to 0.40 s (18% more).

**v0.5**: no slowdown. `compute` 0.31 s, `strings` 0.22 s, `structs` 0.10 s, `arrays` 0.14 s,
`mixed` 0.26 s.

## Memory of the Discord bot

The three `/ping` bots of `examples/discord_bot`, connected to the real Discord. Measured by
Azzury on one machine, noted on 28 December 2026: the memory of the process (RSS) after one
`/ping`.

| Bot | Libraries | Memory (RSS) | Compared to Azur |
| --- | --- | --- | --- |
| **Azur**, `main.azr` | the package `packages/discord`, on libcurl | **15.6 MB** | |
| Python, `bot.py` | `websockets`, and `urllib` from the standard library | 34.6 MB | 2.2 times more |
| Node, `bot.mjs` | no package: the `fetch` and `WebSocket` of Node | 76.9 MB | 4.9 times more |

**This is a single measurement**, of a bot with one command, almost idle. It says nothing about
the memory under load or after several days. The Python and Node versions do not use `discord.py`
or `discord.js`, the usual libraries, which do much more: these numbers do not compare Azur with
them.

## Measuring again

For the five programs: `python3 benchmarks/measure.py`.
