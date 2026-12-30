#!/bin/sh
# Role: check that a program that is too deep gives an error, without crashing.
# Receives: the compiler to test, for example build/azur.
# Produces: the failures, and exit code 1 if there are any.
#
# The programs are built here: they would be unreadable in a file.

source=build/depth.azr
compiler=$1
failures=0

repeat() {
    awk -v text="$1" -v count="$2" \
        'BEGIN { for (i = 0; i < count; i++) printf "%s", text }'
}

# Writes into $source a program of shape $1 and depth $2.
write_program() {
    {
        echo "function main()"
        case $1 in
        parentheses) echo "local x = $(repeat '(' "$2")1$(repeat ')' "$2")" ;;
        unary)       echo "local x = $(repeat '- ' "$2")1" ;;
        chain)       echo "local x = 1$(repeat ' + 1' "$2")" ;;
        calls)       echo "local x = $(repeat 'f(' "$2")1$(repeat ')' "$2")" ;;
        blocks)      echo "$(repeat 'while true do ' "$2")$(repeat 'end ' "$2")" ;;
        fields)      echo "local x = a$(repeat '.b' "$2")" ;;
        methods)     echo "local x = a$(repeat ':b()' "$2")" ;;
        indexes)     echo "local x = $(repeat 'a[' "$2")1$(repeat ']' "$2")" ;;
        types)       echo "local x: $(repeat '{' "$2")int$(repeat '}' "$2") = 1" ;;
        optionals)   echo "local x: int$(repeat '?' "$2") = 1" ;;
        tables)      echo "local x = $(repeat '{ ' "$2")$(repeat ' }' "$2")" ;;
        matches)     echo "$(repeat 'match S.A case B then else ' "$2")$(repeat 'end ' "$2")" ;;
        functions)   echo "$(repeat 'local f = function() ' "$2")$(repeat 'end ' "$2")" ;;
        elseif)      echo "if true then $(repeat 'elseif true then ' "$2")end" ;;
        # Chains of 900 inside parentheses: each measure taken alone
        # is under the limit, but the whole tree is too tall.
        mixed)       echo "local x = $(repeat '(' "$2")1$(repeat "$(repeat ' + 1' 900))" "$2")" ;;
        esac
        echo "end"
        [ "$1" = matches ] && echo "enum S = { A, B }"
    } >"$source"
}

# check SHAPE DEPTH EXPECTED_CODE
check() {
    shape=$1 depth=$2 expected=$3
    write_program "$shape" "$depth"
    actual=$("$compiler" --tree "$source" 2>&1 >/dev/null)
    status=$?

    if [ "$status" -ne "$expected" ]; then
        echo "FAILED $shape $depth: exit code $status instead of $expected"
        failures=$((failures + 1))
    elif [ "$expected" -eq 1 ] && ! echo "$actual" | grep -q "error E0019"; then
        echo "FAILED $shape $depth: expected E0019, got $actual"
        failures=$((failures + 1))
    fi
}

for shape in parentheses unary chain calls blocks fields methods indexes types tables elseif matches; do
    check "$shape" 900 0
    check "$shape" 1001 1
    check "$shape" 100000 1
done
# A series of ? stops at the third one, without recursion.
write_program optionals 100000
"$compiler" --tree "$source" 2>&1 | grep -q "error E0010" || {
    echo "FAILED optionals: expected E0010"
    failures=$((failures + 1))
}
# Each function counts for two levels: itself and its block.
check functions 450 0
check functions 501 1
check functions 100000 1
check mixed 1 0
check mixed 50 1

# The code generator also walks the tree: it must accept what the parser accepts.
for shape in parentheses unary chain elseif matches functions; do
    depth=900
    if [ "$shape" = functions ]; then
        depth=450
    fi
    write_program "$shape" "$depth"
    "$compiler" run "$source"
    status=$?
    if [ "$status" -ne 0 ]; then
        echo "FAILED run $shape $depth: exit code $status"
        failures=$((failures + 1))
    fi
done

if [ "$failures" -gt 0 ]; then
    echo "depth: $failures failure(s)"
    exit 1
fi
echo "depth: OK"
