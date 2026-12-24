#!/bin/sh
# Role: compile all the examples of docs/ai-guide.md and README.md.
# Receives: the compiler to test, for example build/azur.
# Produces: the errors found, and exit code 1 if there are any.
#
# Each ```lua block must be a complete program.

compiler=$1
directory=build/guide
rm -rf "$directory"
mkdir -p "$directory"

awk -v directory="$directory" '
    /^```lua$/ { count++; file = directory "/example" count ".azr"; next }
    /^```$/    { file = ""; next }
    file != "" { print > file }' docs/ai-guide.md README.md

failures=0
count=0
for source in "$directory"/*.azr; do
    count=$((count + 1))
    if ! "$compiler" run "$source" </dev/null; then
        echo "FAILED $source"
        failures=1
    fi >"$directory/output" 2>&1
    if [ "$failures" -ne 0 ]; then
        cat "$directory/output"
        exit 1
    fi
done
if [ "$count" -lt 3 ]; then
    echo "guide: FAILED, examples not found"
    exit 1
fi
echo "guide: OK ($count examples)"
