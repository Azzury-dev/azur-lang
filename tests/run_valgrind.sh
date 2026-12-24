#!/bin/sh
# Role: look for leaks and invalid accesses in the compiler with Valgrind.
# Receives: nothing, tests build/azur and build/test_lexer.
# Produces: the problems found, and exit code 1 if there are any.
#
# Only memory matters here: make test already checks the results. Each run takes
# several seconds, because Valgrind has to read all of LLVM. So they are done
# in parallel, but only 6 at a time: each one takes up to 350 MB of memory.
#
# azur run is not tested: Valgrind cannot run a program whose file is already
# deleted. azur build goes through the same functions.

directory=build/valgrind
rm -rf "$directory"
mkdir -p "$directory/logs"
# Copies, so as not to create executables in tests/.
cp -r tests/programs/*.azr tests/programs/modules "$directory"
cp -r tests/errors tests/format "$directory"

# With --quiet, a log stays empty if all goes well.
{
    echo "build/test_lexer"
    for source in tests/errors/*.azr tests/valid/*.azr; do
        echo "build/azur check $source"
    done
    for source in tests/json/*.azr; do
        echo "build/azur check $source --json"
    done
    for source in tests/trees/*.azr; do
        echo "build/azur --tree $source"
    done
    for source in "$directory"/*.azr; do
        echo "build/azur build $source"
    done
    for source in "$directory"/errors/*.azr "$directory"/format/*.azr; do
        echo "build/azur fmt $source"
    done
    echo "build/azur --llvm $directory/logic.azr"
    echo "build/azur build tests/absent.azr"
    echo "build/azur"
} | xargs -P 6 -L 1 valgrind --quiet --leak-check=full \
    --show-leak-kinds=all --errors-for-leak-kinds=all --read-inline-info=no \
    --log-file="$directory/logs/%p" >/dev/null 2>&1

if [ -z "$(ls "$directory/logs")" ]; then
    echo "valgrind: FAILED, it did not start"
    exit 1
fi
if [ -n "$(cat "$directory"/logs/*)" ]; then
    cat "$directory"/logs/*
    echo "valgrind: FAILED"
    exit 1
fi
echo "valgrind: OK ($(ls "$directory/logs" | wc -l) runs)"
