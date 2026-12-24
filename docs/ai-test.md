# Test with fresh AIs

Question: does an AI that has never seen Azur write a correct program, with only
`docs/ai-guide.md`? Measured on 24 December 2026.

## Method

- Two rounds of 8 different exercises. Each exercise has 10 to 17 hidden tests, which
  compare the output of the program.
- A fresh AI per exercise in Azur. A single AI for the 8 in Python, another for the
  8 in JavaScript.
- In Azur, it receives the statement, the guide and `azur check --json`. It is told not
  to read `src/`, the spec or the examples.
- It never runs its program. It can check it as often as it wants, then
  submit it 6 times at most. A control program grades each attempt.
- Two models: a large one (the one that writes the compiler) and a small one (Haiku).
- One extra attempt, **without the guide**, with the small model: only the error messages
  help it.

Round 1: words, parentheses, spiral, reverse Polish, inventory, maze, roman, grades.
Round 2, after improving the guide and the messages: anagrams, sales, life, calculator,
bank, tree, encoding, weather. It is longer than the first.

## Results

"Rejections": number of checks that found an error. Lines and characters: total
of the 8 solutions, without empty lines or comments for the lines.

| Round | Model | Language | Passed on 1st try | Submissions | Rejections | Lines | Characters |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 1 | large | Azur | 8 out of 8 | 8 | 0 | 455 | 11,418 |
| 1 | large | Python | 8 out of 8 | 8 | 0 | 129 | 4,184 |
| 1 | large | JavaScript | 8 out of 8 | 8 | 0 | 173 | 5,684 |
| 1 | small | Azur | 8 out of 8 | 8 | 0 | 554 | 13,113 |
| 1 | small | Python | 8 out of 8 | 8 | 0 | 188 | 6,025 |
| 1 | small | JavaScript | 8 out of 8 | 8 | 0 | 233 | 7,065 |
| 2 | large | Azur | 8 out of 8 | 8 | 2 | 638 | 15,845 |
| 2 | large | Python | 8 out of 8 | 8 | 0 | 232 | 7,287 |
| 2 | large | JavaScript | 8 out of 8 | 8 | 0 | 230 | 7,562 |
| 2 | small | Azur | 8 out of 8 | 8 | 1 | 735 | 18,767 |
| 2 | small | Python | 8 out of 8 | 8 | 0 | 307 | 9,502 |
| 2 | small | JavaScript | 8 out of 8 | 8 | 0 | 405 | 12,299 |
| 1 | small, without guide | Azur | 8 out of 8 | 8 | 67 | | |
| 2 | small, without guide | Azur | 8 out of 8 | 8 | 66 | 681 | 18,423 |

## What this shows

- **Writing correctly: a tie.** Everything passes on the first try in all three languages. These
  exercises are therefore too easy to tell the languages apart, and do not prove
  that Azur is better.
- **Length: Azur clearly loses.** From 2.4 to 3.5 times more lines than Python, and from
  1.8 to 2.8 times more than JavaScript. The benchmarks gave a much smaller gap,
  because their programs were written the same way in each language.
- **The guide matters a lot**: from 0 to 2 rejections with it, more than 60 without it.
- **The new messages did not lower the rejections without the guide**: 67 then 66. Round 2
  is longer, so the comparison is not exact, but no gain is proven.
  The cause is visible: a syntax error stops the reading, so they appear
  one by one.

## Why Azur is longer

From the solutions and the remarks of the AIs, in order of importance:

1. No dictionary: a search in an array each time. Planned for v0.4.
2. No provided sort: each program rewrites its own.
3. No `<` between strings: alphabetical order takes about ten lines.
4. `T?` without a default value: `s:to_int()` needs an `if` where Lua writes `or 0`.
5. No number format (2 decimals), no function that strips spaces, and no
   inverse of `s:byte(i)`.

Points 2 to 5 are not in the spec: they are proposed in `docs/decisions.md`.

## Frequent errors in Azur

With the guide, only three: `"\r"`, which does not exist (twice), and an `int?` compared
to an `int` with `==`. Without the guide:

| Habit | Azur's answer since round 1 |
| --- | --- |
| `io.read()`, `table.insert(t, v)`, `tostring(x)`, `tonumber(s)` | The Azur equivalent |
| `string[]`, `list<int>` | "an array is written {T}" |
| `for _, x in ipairs(t)`, anonymous function, parameter without a type | A specific message for each case |
| `x or 0` on a `T?` | "for a default value, use if" |
| `<` between strings | "expected int, got string" |
| `T?` used without a test | "test it first with ~= nil, in a variable" |

## Changes made after round 1

The guide states what the AIs had had to guess: `elseif`, references, empty strings from
`split`, rounding of `//`, `{{T}}` grids, `return` after a `nil` test. The error
messages recognize Lua habits (`lua_hints` table in `src/diagnostic.c`).
After round 2, the guide also gives the escapes and what `to_int` accepts.
