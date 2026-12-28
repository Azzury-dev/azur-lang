#!/bin/sh
# Role: look for leaks and invalid accesses in compiled programs.
# Receives: the compiler to test, for example build/azur.
# Produces: the problems found, and exit code 1 if there are any.
#
# A program stopped by an error does not free its memory, Linux does it:
# for such a program, only invalid accesses matter.

. tests/system.sh
skip_on_windows "leaks" "Valgrind does not exist there, the code is the same as on Linux" && exit 0
compiler=$1
directory=build/leaks
rm -rf "$directory"
mkdir -p "$directory/logs"
cp -r tests/programs/*.azr tests/programs/modules "$directory"

# Separate loop: in the next one, on the left of a |, exit would not quit the
# script.
for source in "$directory"/*.azr; do
    "$compiler" build "$source" || exit 1
done

for source in "$directory"/*.azr; do
    program=${source%.azr}
    name=$(basename "$program")
    case $(tail -n 1 "tests/programs/$name.expected") in
    "[code 0]") echo "--leak-check=full $program" ;;
    *) echo "--leak-check=no $program" ;;
    esac
done | xargs -P "$(nproc)" -L 1 valgrind --quiet --show-leak-kinds=all \
    --errors-for-leak-kinds=all --log-file="$directory/logs/%p" >/dev/null 2>&1

# xargs gives an empty input: the one that reads input is run again separately.
valgrind --quiet --leak-check=full --show-leak-kinds=all --errors-for-leak-kinds=all \
    --log-file="$directory/logs/%p" "$directory/input" one two <"$0" >/dev/null 2>&1

if [ -z "$(ls "$directory/logs")" ]; then
    echo "program memory: FAILED, valgrind did not start"
    exit 1
fi
if [ -n "$(cat "$directory"/logs/*)" ]; then
    cat "$directory"/logs/*
    echo "program memory: FAILED"
    exit 1
fi
echo "program memory: OK ($(ls "$directory/logs" | wc -l) runs)"
