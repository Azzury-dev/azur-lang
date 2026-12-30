#!/bin/sh
# Role: test azur build, azur run and --llvm on disk.
# Receives: the compiler to test, for example build/azur.
# Produces: the failures, and exit code 1 if there are any.

. tests/system.sh
directory=$root/build/tests
rm -rf "$directory"
mkdir -p "$directory/temporary" "$directory/source"
# azur must create its temporary files there: we check that nothing is left.
export TMPDIR="$directory/temporary"
export TMP="$TMPDIR" TEMP="$TMPDIR" # The names of Windows.
compiler=$1
failures=0

# expect DESCRIPTION ACTUAL EXPECTED
expect() {
    if [ "$2" != "$3" ]; then
        echo "FAILED $1: expected '$3', got '$2'"
        failures=$((failures + 1))
    fi
}

write_program() {
    printf 'function main()\n  print(%s)\nend\n' "$2" >"$1"
}

# Names that a shell, cc or ld could misunderstand.
for name in simple 'two words' "it's café" 'a"b' '$HOME' '`id`' 'x;exit 3' 'a&b|c' \
    '*' '-o' '@file' 'a%sb' '%s' 'a\b' 'point.point' '(a)' 'a,b' 'a
b'; do
    case $name in
    *'"'* | *'|'* | *'*'* | *'\'* | *'
'*) skip_on_windows "file called $name" "Windows forbids this character" && continue ;;
    esac
    source="$directory/source/$name.azr"
    write_program "$source" 42
    expect "build $name" "$("$compiler" build "$source" 2>&1; echo $?)" 0
    expect "execution $name" "$("$directory/source/$name" 2>&1; echo $?)" "42
0"
    expect "run $name" "$("$compiler" run "$source" 2>&1; echo $?)" "42
0"
done

# Same risks with a relative path, which really starts with - or @.
relative=$(pwd)/$compiler
for name in -o @file; do
    rm "$directory/source/$name"
    expect "relative build $name" \
        "$(cd "$directory/source" && "$relative" build "$name.azr" 2>&1; echo $?)" 0
    expect "relative execution $name" "$("$directory/source/$name")" 42
done

# A second build replaces the executable.
write_program "$directory/source/simple.azr" 43
"$compiler" build "$directory/source/simple.azr"
expect "second build" "$("$directory/source/simple")" 43

# Errors: no executable, exit code 1.
write_program "$directory/source/faulty.azr" unknown
"$compiler" build "$directory/source/faulty.azr" 2>/dev/null
expect "exit code of a faulty program" $? 1
expect "executable of a faulty program" "$(ls "$directory/source/faulty$exe" 2>/dev/null)" ""
write_program "$directory/source/without_extension" 1
"$compiler" build "$directory/source/without_extension" 2>/dev/null
expect "exit code without .azr extension" $? 1
mkdir "$directory/source/folder$exe"
write_program "$directory/source/folder.azr" 1
"$compiler" build "$directory/source/folder.azr" 2>/dev/null
expect "exit code if the linker fails" $? 1

# A full disk must not go unnoticed.
no_full="/dev/full does not exist for a Windows program"
if ! skip_on_windows "full disk" "$no_full"; then
    "$directory/source/simple" >/dev/full 2>/dev/null
    expect "exit code if the output is full" $? 1
fi

expect "--llvm montre main" \
    "$("$compiler" --llvm "$directory/source/simple.azr" | grep -c 'define internal void @azur_fn_main')" 1
expect "temporary files" "$(ls -A "$TMPDIR")" ""

# extern with a library of our own, outside the usual linker folders.
cat >"$directory/trial.c" <<'END'
#include <stdbool.h>
#include <stdint.h>
bool invert(bool value) { return !value; }
int64_t count(bool a, bool b, int64_t n) { return a * 100 + b * 10 + n; }
double average(double a, double b) { return (a + b) / 2; }
END
cc -c "$directory/trial.c" -o "$directory/trial.o"
ar rcs "$directory/libtrial.a" "$directory/trial.o"
cat >"$directory/source/extern.azr" <<'END'
extern "trial" function invert(value: bool): bool
extern "trial" function count(a: bool, b: bool, n: int): int
extern "trial" function average(a: float, b: float): float
function main()
  for i = 1, 2 do
    print(invert(i % 2 ~= 0))
    print(count(i % 2 ~= 0, invert(i % 2 ~= 0), i))
  end
  print(average(1.0, 2.0))
end
END
expect "C library" "$(LIBRARY_PATH="$directory" "$compiler" run "$directory/source/extern.azr" 2>&1)" \
    "false
101
true
12
1.5"
"$compiler" build "$directory/source/extern.azr" 2>/dev/null
expect "missing C library" $? 1

# A file written by a Windows editor, with \r\n at the end of the lines.
printf '\357\273\277-- a comment\r\nfunction main()\r\n  local text = `a{1}`\r\n  print("b" .. text)\r\nend\r\n' \
    >"$directory/source/crlf.azr"
expect "lines that end with CRLF" "$("$compiler" run "$directory/source/crlf.azr" 2>&1)" ba1
printf 'function main()\r\n  print("a)\r\nend\r\n' >"$directory/source/crlf.azr"
expect "error with CRLF" \
    "$("$compiler" check "$directory/source/crlf.azr" 2>&1 | sed 's/.*crlf.azr//')" \
    ":2:9: error E0006: string not closed before the end of the line: '\"a)'"

# Standard input: empty lines, last line without line break, long line, end.
cat >"$directory/source/input.azr" <<'END'
function main()
  local number = 0
  local line = read_line()
  while line ~= nil do
    number = number + 1
    print(string(number) .. ":" .. string(#line) .. ":" .. line:sub(1, 5))
    line = read_line()
  end
  print(read_line() == nil)
end
END
"$compiler" build "$directory/source/input.azr"
expect "lines read" "$(printf 'one\n\n%0200d\ncafé' 0 | "$directory/source/input")" "1:3:one
2:0:
3:200:00000
4:5:café
true"
expect "empty input" "$("$directory/source/input" </dev/null)" true
expect "input with run" "$(echo one | "$compiler" run "$directory/source/input.azr")" "1:3:one
true"

# Program arguments.
cat >"$directory/source/args.azr" <<'END'
function main()
  local args = program_args()
  print(string(#args) .. "[" .. args:join("][") .. "]")
end
END
"$compiler" build "$directory/source/args.azr"
expect "without argument" "$("$directory/source/args")" "0[]"
expect "with arguments" "$("$directory/source/args" 'a b' '' --json)" "3[a b][][--json]"
expect "arguments with run" "$("$compiler" run "$directory/source/args.azr" x --json)" "2[x][--json]"
"$compiler" build "$directory/source/args.azr" extra 2>/dev/null
expect "build with an extra argument" $? 1

# Infinite recursion: a message, exit code 1, and no lost print. n is the last number
# printed: it must be equal to the number of lines.
cat >"$directory/source/infinite.azr" <<'END'
function descend(n: int): int
  local strings = { string(n) }
  print(strings:join(""))
  return descend(n + 1) + #strings
end
function main()
  print(descend(1))
end
END
"$compiler" build "$directory/source/infinite.azr"
cat >"$directory/source/loop.azr" <<'END'
function f(n: int): int
  return g(n)
end
function g(n: int): int
  return f(n)
end
function main()
  print("before")
  print(f(1))
end
END
"$compiler" build "$directory/source/loop.azr"
expect "infinite recursion at the end of a function" \
    "$(timeout 10 "$directory/source/loop" 2>&1; echo $?)" "before
azur: error E0210: too many nested calls, probably an infinite recursion
1"
cat >"$directory/source/loop.azr" <<'END'
import "std/coroutine" as coroutine
function f(n: int): int
  return f(n + 1)
end
function main()
  print("before")
  coroutine.resume(coroutine.create(function() print(f(1)) end))
end
END
"$compiler" build "$directory/source/loop.azr"
expect "infinite recursion in a coroutine" \
    "$(timeout 10 "$directory/source/loop" 2>&1; echo $?)" "before
azur: error E0210: too many nested calls, probably an infinite recursion
1"
cat >"$directory/source/loop.azr" <<'END'
function main()
  local function f(n: int): int return f(n + 1) end
  print("before")
  print(f(1))
end
END
"$compiler" build "$directory/source/loop.azr"
expect "infinite recursion of a local function" \
    "$(timeout 10 "$directory/source/loop" 2>&1; echo $?)" "before
azur: error E0210: too many nested calls, probably an infinite recursion
1"
for size in 256 1000 8192; do
    if [ $size -ne 8192 ]; then
        skip_on_windows "stack of $size KB" "the size of the stack is written in the program" &&
            continue
    fi
    message=$($is_windows || ulimit -s $size; "$directory/source/infinite" 2>&1 >"$directory/infinite.txt"; echo "$?")
    expect "infinite recursion, stack of $size KB" "$message" \
        "azur: error E0210: too many nested calls, probably an infinite recursion
1"
    # The stack can overflow in the middle of a print: only the complete lines count.
    lines=$(wc -l <"$directory/infinite.txt")
    expect "print before the infinite recursion, $size KB" \
        "$(head -n "$lines" "$directory/infinite.txt" | tail -n 1)" "$lines"
done

# The exit code, from the program itself and through azur run. expect_code DESCRIPTION LINE CODE
expect_code() {
    printf 'import "std/os" as os\nimport "std/coroutine" as coroutine\nfunction main()\n  os.exit(#program_args())\nend\nfunction other()\n  coroutine.yield(1)\nend\n' |
        sed "s/^  os.exit.*/  $2/" >"$directory/source/code.azr"
    "$compiler" build "$directory/source/code.azr"
    "$directory/source/code" >/dev/null 2>&1
    expect "exit code: $1" $? "$3"
    "$compiler" run "$directory/source/code.azr" >/dev/null 2>&1
    expect "exit code with run: $1" $? "$3"
}
# What print writes and what os.print_error writes are separate, but in order if together.
printf 'import "std/os" as os\nfunction main()\n  print("one")\n  os.print_error("two é")\n  print("three")\n  os.print_error("")\nend\n' \
    >"$directory/source/streams.azr"
"$compiler" build "$directory/source/streams.azr"
expect "output" "$("$directory/source/streams" 2>/dev/null | tr -d '\r')" "one
three"
expect "error output" "$("$directory/source/streams" 2>&1 >/dev/null | tr -d '\r'; echo end)" "two é

end"
expect "both outputs" "$("$directory/source/streams" 2>&1 | tr -d '\r'; echo end)" "one
two é
three

end"

expect_code "os.exit(0)" 'os.exit(0) error("not reached")' 0
expect_code "os.exit(255)" 'os.exit(255)' 255
expect_code "error" 'error("not caught")' 1
expect_code "error of the program" 'print(1 \/\/ #program_args())' 1
expect_code "error in a coroutine" 'coroutine.resume(coroutine.create(function() error("a") end))' 1
expect_code "error caught" 'local ok = pcall(function() error("caught") end)' 0
"$compiler" run "$directory/source/faulty.azr" >/dev/null 2>&1
expect "exit code with run: faulty program" $? 1

# --release removes the contracts, but not the other checks.
cat >"$directory/source/contract.azr" <<'END'
function f(n: int): int
  requires n > 0
  return 10 // n
end
function main()
  print(f(-1))
  print(f(0))
end
END
"$compiler" build "$directory/source/contract.azr"
expect "contract" "$("$directory/source/contract" 2>&1 | grep -c 'E0212')" 1
"$compiler" build "$directory/source/contract.azr" --release
expect "contract with --release" "$("$directory/source/contract" 2>&1 | sed 's/.*error //')" "-10
E0202: division by zero"

# The examples and the benchmark programs must stay valid.
for source in examples/*.azr benchmarks/*.azr; do
    expect "check $source" "$("$compiler" check "$source" 2>&1; echo $?)" 0
done

# An output that cannot be written is a failure, not a success.
write_program "$directory/source/full.azr" 42
skip_on_windows "full output" "$no_full" || for options in "check $directory/source/full.azr --json" "--tree $directory/source/full.azr"; do
    # Without quotes: the build/tests path must not contain a space.
    $compiler $options >/dev/full 2>/dev/null
    expect "full output: $options" "$?" 1
done

# make install: azur works from any folder, through the link in bin.
# PUBLISHED is for run_installed.sh, whose azur does not come from build/.
if [ -z "$PUBLISHED" ]; then
    prefix=$directory/installed
    installed=$prefix/bin/azur
    $is_windows && installed=$prefix/lib/azur/azur.exe # No link: see the Makefile.
    make install DESTDIR= PREFIX="$prefix" >/dev/null
    mkdir -p "$directory/elsewhere"
    cat >"$directory/elsewhere/main.azr" <<'END'
import "std/json" as json
function main()
  print(json.encode({ 1, 2 }))
end
END
    expect "installed compiler" \
        "$(cd "$directory/elsewhere" && "$installed" run main.azr 2>&1)" "[1,2]"
    expect "azur --version" "$("$installed" --version)" \
        "azur $(sed -n 's/^#define AZUR_VERSION "\(.*\)"$/\1/p' src/version.h)"
    expect "azur --help" "$("$installed" --help | head -n 1)" "usage: azur COMMAND file.azr"
    make uninstall PREFIX="$prefix" >/dev/null
    expect "make uninstall" "$(find "$prefix" -type f -o -type l)" ""
fi

if [ "$failures" -gt 0 ]; then
    echo "build and run: $failures failure(s)"
    exit 1
fi
echo "build and run: OK"
