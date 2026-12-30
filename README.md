# Azur

A small compiled language that reads like Lua. Types are checked before the program runs,
memory is freed without a garbage collector, and `azur build` gives a native executable.

```lua
import "std/json" as json

type Player = { name: string, hp: int, friend: Player? }

function Player.hit(self: Player, damage: int)
  requires damage > 0
  self.hp = (self.hp - damage):max(0)
end

function main()
  local players: {Player} = { { name = "Alice", hp = 30 }, { name = "Bob", hp = 80 } }
  players[1].friend = players[2]
  players[2]:hit(65)

  players:sort(function(a, b) return a.hp < b.hp end)
  for _, player in ipairs(players) do
    print(`{player.name} has {player.hp} HP`)
  end

  local friend = players[2].friend
  if friend ~= nil then -- Without this test, friend.name does not compile.
    print(json.encode({ winner = friend.name }))
  end
end
```

```
$ azur run game.azr
Bob has 15 HP
Alice has 30 HP
{"winner":"Bob"}
```

**State**: version 1.1. A program that compiles today will continue to compile and to give the same
result with every 1.x version: see [docs/v1-freeze.md](docs/v1-freeze.md).

**Designed by Azzury, written with AI assistance.** The code is reviewed by a human and aims to be
easy to read, and the tests run under Valgrind and AddressSanitizer, but judge for yourself.

## Installing

The files are on the [page of the releases](https://github.com/Azzury-dev/azur-lang/releases).

**Windows** 10 (version 1903) or 11, x86-64: run `azur-VERSION-windows-x64-setup.exe`, then open a new
terminal. It asks for no administrator rights and needs nothing else, not even a C compiler. Windows
warns that the file is not signed: *More info*, then *Run anyway*. The `.zip` holds the same files,
without installation: add its folder to your `PATH`.

**Linux**, x86-64, with glibc 2.35 or later (Ubuntu 22.04, Fedora 36...): GCC is needed, to link the
programs (`sudo apt install gcc`, `sudo dnf install gcc`).

```
mkdir -p ~/.local/lib ~/.local/bin
tar -xzf azur-VERSION-linux-x64.tar.gz -C ~/.local/lib
ln -s ../lib/azur/azur ~/.local/bin/azur
```

`~/.local/bin` must be in your `PATH`. To update, delete `~/.local/lib/azur` first.

On both systems, `azur add` needs git. `SHA256SUMS` gives the fingerprint of each file.

### From the sources

On Arch Linux:

```
sudo pacman -S --needed base-devel llvm curl git
git clone https://github.com/Azzury-dev/azur-lang.git
cd azur-lang
make install
```

This installs `azur` in `~/.local`. `make install PREFIX=/other/folder` puts it elsewhere, and
`make uninstall` removes it. On Windows, in the UCRT64 terminal of [MSYS2](https://www.msys2.org), with
the packages listed in [tests.yml](.github/workflows/tests.yml): `make`, then `build/azur.exe`.

## Using

```
azur run main.azr                compiles and runs
azur build main.azr --release    creates the executable main
azur check main.azr --json       the errors, for a tool
azur fmt main.azr                tidies up the file
azur add user/repo               adds a package
```

For VS Code, see [editors/vscode](editors/vscode/README.md). For Neovim, Zed and the others,
[docs/editors.md](docs/editors.md).

## What it has

- Types found by the compiler: `local n = 1` is an `int`. No implicit conversion.
- `nil` only where the type says so, with `T?`, and tested before use.
- Enums whose cases carry values, and `match`, which does not compile if a case is missing.
- Structs, methods, arrays, dictionaries, functions as values, coroutines, modules.
- `error` and `pcall`, and contracts: `requires`, `ensures`.
- Integer overflow, division by zero and indexes out of bounds stop the program with a clear
  message, instead of giving a wrong result.
- C libraries called directly: `extern "m" function cos(x: float): float`.
- `std/json`, `std/file`, `std/http`, `std/websocket`, `std/math`, `std/time`, `std/os`,
  `std/terminal`, and
  [packages](docs/packages.md) with a lock file.

## Speed

Five programs written the same way in each language, best of 5 runs, AMD Ryzen 7 7735HS,
Python 3.14 and Node 26:

| Program | Azur | JavaScript | Python |
| --- | --- | --- | --- |
| `compute`: numbers | 0.31 s | 1.55 s | 8.24 s |
| `strings`: small strings | 0.22 s | 0.37 s | 0.98 s |
| `structs`: three million objects | 0.10 s | 0.09 s | 1.65 s |
| `arrays`: primes, matrices, sorting | 0.14 s | 0.32 s | 3.52 s |
| `mixed`: a small game | 0.26 s | 0.38 s | 2.82 s |

These programs are short, and chosen by the authors of Azur: they do not say how a large program
behaves. C stays ahead: on `fib(40)`, it is about 2 times faster, because it does not check
overflows. Python programs are shorter. Details, and how to measure again:
[docs/benchmarks.md](docs/benchmarks.md).

The same `/ping` bot on the real Discord, memory (RSS) after one `/ping`:

| Azur | Python | Node |
| --- | --- | --- |
| 15.6 MB | 34.6 MB | 76.9 MB |

This is a single measurement, on one machine. The Azur bot uses `packages/discord`, on libcurl. The
Python bot uses `websockets` and the standard library, the Node bot only what Node provides:
neither uses `discord.py` or `discord.js`.

## Limits

- Linux and Windows, x86-64 only.
- Two tables that refer to each other are never freed, unless one of the two fields is `weak`.
- One thread. Network requests wait for their end.
- No generics for your own types and functions, only for those of the library.
- A `string` contains bytes: `#"é"` is 2.
- No debugger, no language server. A young language has bugs.

## Learning more

- [docs/ai-guide.md](docs/ai-guide.md): the whole language in a few pages, for humans and AIs.
- [docs/spec.md](docs/spec.md): the reference.
- [docs/releasing.md](docs/releasing.md): how to publish a version.
- [docs/architecture.md](docs/architecture.md): how the compiler works, how to change it.
- [examples](examples): programs to try.
- [packages/discord](packages/discord): a package, to write a Discord bot.

`make test` runs the tests, which also need Python 3 and Valgrind. License: [MIT](LICENSE).
