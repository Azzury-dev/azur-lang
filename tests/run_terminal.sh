#!/bin/sh
# Role: check std/terminal: the names of the keys, and that the terminal is always put back.
# Receives: the compiler to test, for example build/azur.
# Produces: the failures, and exit code 1 if there are any.

. tests/system.sh
folder=build/terminal
mkdir -p "$folder"
cp tests/terminal/keys.azr "$folder"
"$1" build "$folder/keys.azr" || exit 1
program="$folder/keys$exe"
system=linux
$is_windows && system=windows
failures=0
python3 tests/terminal/names.py "$program" || failures=1
python3 "tests/terminal/$system.py" "$program" || failures=1
exit $failures
