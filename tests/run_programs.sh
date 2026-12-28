#!/bin/sh
# Role: test the whole compiler on .azr files.
# Receives: the compiler to test, for example build/azur.
# Produces: the differences found, and exit code 1 if there are any.
#
# tests/errors/NAME.azr must fail with the message of NAME.expected.
# tests/trees/NAME.azr must succeed and print the tree of NAME.expected.
# tests/valid/NAME.azr must succeed without printing anything.
# tests/programs/NAME.azr is run with azur run: NAME.expected contains everything it
# prints, then a line [code N] with its exit code.
# tests/json/NAME.azr is checked with --json: same principle as programs.
# Run from the root of the project: the messages contain the path.

. tests/system.sh
compiler=$1
failures=0

# is_left_out AZR_FILE: see tests/windows_skips.txt.
is_left_out() {
    reason=$(sed -n "s|^${1#tests/} ||p" tests/windows_skips.txt)
    [ -n "$reason" ] && skip_on_windows "$1" "$reason"
}

# check AZR_FILE EXPECTED_FILE EXPECTED_CODE ACTUAL_CODE ACTUAL_TEXT
check() {
    # A crash gives an exit code above 128.
    if [ "$4" -ne "$3" ]; then
        echo "FAILED $1: exit code $4 instead of $3"
        echo "$5"
        failures=$((failures + 1))
    elif [ "$5" != "$(cat "$2")" ]; then
        echo "FAILED $1: different text (< expected, > actual)"
        echo "$5" | diff "$2" -
        failures=$((failures + 1))
    fi
}

for source in tests/errors/*.azr; do
    actual=$("$compiler" check "$source" 2>&1)
    check "$source" "${source%.azr}.expected" 1 $? "$actual"
done

for source in tests/trees/*.azr; do
    actual=$("$compiler" --tree "$source" 2>&1)
    check "$source" "${source%.azr}.expected" 0 $? "$actual"
done

for source in tests/valid/*.azr; do
    actual=$("$compiler" check "$source" 2>&1)
    check "$source" /dev/null 0 $? "$actual"
done

for source in tests/programs/*.azr; do
    is_left_out "$source" && continue
    # The program receives its own text as input.
    actual=$("$compiler" run "$source" <"$source" 2>&1; echo "[code $?]")
    check "$source" "${source%.azr}.expected" 0 0 "$actual"
done

for source in tests/json/*.azr; do
    actual=$("$compiler" check "$source" --json 2>&1; echo "[code $?]")
    check "$source" "${source%.azr}.expected" 0 0 "$actual"
done

if [ "$failures" -gt 0 ]; then
    echo "programs: $failures failure(s)"
    exit 1
fi
echo "programs: OK"
