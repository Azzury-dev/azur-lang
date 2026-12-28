#!/bin/sh
# Role: test azur fmt.
# Receives: the compiler to test, for example build/azur.
# Produces: the failures, and exit code 1 if there are any.
#
# tests/format/NAME.azr must become NAME.expected. Then, on a copy of all the .azr files
# of the project: same tree, a second formatting changes nothing, and the starting
# indentation does not matter. azur fmt itself checks that all the comments are there.

. tests/system.sh
compiler=$root/$1
directory=$root/build/format
rm -rf "$directory"
mkdir -p "$directory"
cp -r tests examples benchmarks runtime "$directory"
failures=0
count=0

fail() {
    echo "FAILED $1: $2"
    failures=$((failures + 1))
}

for source in tests/format/*.azr; do
    "$compiler" fmt "$directory/$source" || fail "$source" "exit code"
    diff "${source%.azr}.expected" "$directory/$source" || fail "$source" "different text"
done

cd "$directory" || exit 1
for source in $(find . -name '*.azr'); do
    cp "$source" original
    if ! "$compiler" fmt "$source" 2>errors; then
        # Badly written file: an error that says so, and nothing else.
        grep -q 'error E0' errors || fail "$source" "$(cat errors)"
        cmp -s "$source" original || fail "$source" "modified despite the error"
        continue
    fi
    count=$((count + 1))
    cp "$source" formatted
    "$compiler" fmt "$source"
    cmp -s "$source" formatted || fail "$source" "the second time changes the file"

    "$compiler" --tree "$source" >after 2>&1
    cp original "$source"
    "$compiler" --tree "$source" >before 2>&1
    # An import error contains a position, which may have changed.
    grep -q ': error E' before || cmp -s before after || fail "$source" "different tree"

    sed 's/^[ \t]*//' original >"$source"
    "$compiler" fmt "$source"
    cmp -s "$source" formatted || fail "$source" "the starting indentation matters"
    cp formatted "$source"
done
[ "$count" -gt 100 ] || fail "file list" "only $count"

# The line ends of Windows stay.
printf 'function main()\r\nprint(1) -- one\r\nend' >crlf.azr
"$compiler" fmt crlf.azr || fail "CRLF" "exit code"
printf 'function main()\r\n  print(1) -- one\r\nend\r\n' | cmp -s - crlf.azr || fail "CRLF" "changed"

# A zero byte in a comment does not end the file.
printf 'function main()\r\n-- a\0b\r\nprint(1)\r\nend\r\n' >crlf.azr
"$compiler" fmt crlf.azr || fail "CRLF and zero" "exit code"
printf 'function main()\r\n  -- a\0b\r\n  print(1)\r\nend\r\n' | cmp -s - crlf.azr ||
    fail "CRLF and zero" "changed"

# A link stays a link, the permissions stay the same, and nothing is left behind.
mkdir disk
printf 'function main()\nprint(1)\nend' >disk/real.azr
$is_windows || chmod 750 disk/real.azr
ln -s real.azr disk/link.azr
"$compiler" fmt disk/link.azr
[ -L disk/link.azr ] || fail "link" "replaced by a file"
skip_on_windows "permissions" "a file takes those of its folder" ||
    [ "$(stat -c %a disk/real.azr)" = 750 ] || fail "permissions" "changed"
[ "$("$compiler" run disk/real.azr)" = 1 ] || fail "link" "program damaged"
[ "$(ls disk | wc -l)" = 2 ] || fail "folder" "temporary file left behind"
: >disk/empty.azr
"$compiler" fmt disk/empty.azr || fail "empty file" "refused"
[ -s disk/empty.azr ] && fail "empty file" "filled"
"$compiler" fmt disk/missing.azr 2>/dev/null && fail "missing file" "accepted"

if [ "$failures" -gt 0 ]; then
    echo "azur fmt: $failures failure(s)"
    exit 1
fi
echo "azur fmt: OK ($count files)"
