# Changelog

What changes for someone who writes programs in Azur. `docs/progress.md` has the details.

## 1.4.0, not published yet

- `import "std/os" as os`, then `os.print_error(text)` writes on the error output.
- `t:slice(2, 4)` gives a part of an array, with the positions of `s:sub`.

## 1.3.0, not published yet

- `import "std/os" as os`, then `os.exit(code)` stops the program with this exit code.
- `"abc":upper()` works without parentheses around the text.
- `type Formula = ({[string]: float}) -> float`: another name for any type.
- `enum Shape = { Circle(radius: float), Empty }` and `match`: a value that is one of several cases. The
  compiler refuses a `match` that forgets a case.
- `import "std/terminal" as terminal`, then `terminal.read_key()` gives a key without waiting for Enter: `"a"`,
  `"up"`, `"enter"`... The terminal is always put back, even after Ctrl-C. `terminal.read_key(0.05)` waits at most
  0.05 second then gives `"timeout"`, for a game that must not stop.
- VS Code places `case`, `else` and `end` as `azur fmt` does, while you type.
- On Windows, Ctrl-C also puts back the way the terminal shows accents.

## 1.2.0, 29 December 2026

- `azur lsp`, a language server: suggestions, errors while writing, documentation, renaming, formatting.
- The VS Code extension uses it, and has snippets. `docs/editors.md` is for Neovim and Zed.
- `azur check` no longer crashes after a `pcall` that names a result the function does not give.

## 1.1.0, 29 December 2026

- Windows: installer, archive, and the same behavior as on Linux.

## 1.0, 28 December 2026

- First stable version. `docs/v1-freeze.md` says what will not change.
