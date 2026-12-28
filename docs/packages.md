# Packages

A package is a folder of `.azr` files that several projects can use. It comes from a git
repository, on GitHub or elsewhere, or from a folder of your computer.

## Using a package

```
azur init                     creates azur.toml and main.azr in the current folder
azur add bob/colors           adds the latest version of github.com/bob/colors
azur add bob/colors@1.2.0     adds this version
azur remove colors            removes it
azur install                  installs what azur.toml asks for: to do after git clone
azur update                   moves to the latest compatible versions
azur update colors            the same, for a single package
```

Then, in the program:

```lua
import "pkg/colors" as colors
```

`azur add` also accepts:

- `https://example.com/bob/colors.git@1.2.0` or `git@example.com:bob/colors@1.2.0`: any git
  repository, even a private one if `git clone` works without a question.
- `bob/colors@main`: a branch, or a full commit. `azur update` reads the branch again.
  Its name cannot contain spaces or accents.
- `../colors`: a folder of your computer. It is copied: after a change, `azur update colors`.

## The files

`azur.toml` describes the project. You can change it by hand, then run `azur install`:

```toml
format = 1                  # Version of this file format. Always first.
name = "game"
version = "0.1.0"
azur = "0.6.0"              # Oldest version of Azur that works. Optional.

[dependencies]
colors = "bob/colors@1.2.0"
```

`azur.lock` is written by azur. For each package, it notes the exact commit and a fingerprint
of its files. Keep it in git: everyone then gets the same files.

`pkg/` contains the packages. Do not put it in git, and do not change it: azur would refuse to
compile. Once they are there, everything works without Internet.

## Versions

`1.2.0` means "1.2.0, or a later compatible version". Two versions are compatible if they start
with the same number, `1.2.0` and `1.5.0`. Before 1.0.0, the second number must also be the same.

Only one version of each package is installed: the highest one that somebody asks for, never a
higher one. If two packages ask for incompatible versions, azur says who asks for what:

```
azur: error E0914: two versions of the same package that cannot replace each other:
games asks for https://github.com/bob/colors 2.0.0, but shapes asks for 1.2.0
```

A branch or a commit is only compatible with itself.

The files of a version must never change: `azur.lock` keeps the commit, even if the author
moves the tag. The order of the dependencies in `azur.toml` changes nothing.

## Creating a package in 5 minutes

1. Create a folder, then its two files:

   ```
   mkdir colors && cd colors && git init && azur init
   ```

   `name` in `azur.toml` is the name of the package: small letters, digits, `-` and `_`.

2. Write `colors.azr`: `import "pkg/colors"` reads the file that has the name of the package. Mark
   with `export` what others can use:

   ```lua
   export type Color = { red: int, green: int, blue: int }

   export function black(): Color
     return { red = 0, green = 0, blue = 0 }
   end
   ```

   Other files are possible: `import "names" as names` from `colors.azr`, or
   `import "pkg/colors/names" as names` from the program that uses the package.

3. Try it. In `main.azr`, which serves as an example:

   ```lua
   import "colors" as colors

   function main()
     print(colors.black().red)
   end
   ```

4. Publish it: a version is a git tag.

   ```
   git add -A && git commit -m "First version"
   git tag v0.1.0
   git push origin main v0.1.0
   ```

   Put the same version in `azur.toml`. Never move a tag: publish a new version.

A package that uses other packages adds them with `azur add`, like a program. If it uses a C
library with `extern "curl"`, its `azur.toml` must say it, before `[dependencies]`:
`c_libraries = ["curl"]`. `azur add` then shows it to whoever installs the package.

### Changing a package without breaking programs

- A new field in an exported `type` breaks the programs that create this table, unless its type is
  a `T?`: the field can then be missing.
- A new parameter at the end of a function breaks no call if it is a `T?` or an `any`.
  Only a program that keeps the function in a variable with a written type must change it.
- So for a function that may receive more and more settings, take a table of `T?` fields, like
  `http.Options`: `export type Options = { timeout: float?, retries: int? }`.
- Any other change of an exported name, parameter or result needs a new major version.

## Safety

- Nothing of a package runs during the installation: neither script nor git hook.
- azur only writes in `pkg/`, `azur.toml` and `azur.lock`. Links are never followed.
- Files that do not match `azur.lock` are refused, during the installation and the compilation.
- An installation that fails, or that you stop, leaves the project as it was. If azur is killed
  (`kill -9`) at the worst time, delete `pkg/`, then `azur install`.
- Two commands started at the same time wait for each other.
- A package cannot import files outside of its folder.

But a package is a program: once compiled into yours, it can do everything that yours can.
Only add those you trust.
