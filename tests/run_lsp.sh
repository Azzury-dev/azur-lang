#!/usr/bin/env bash
# Tests azur lsp: what it answers, files cut at random, memory and speed.
# Usage: tests/run_lsp.sh COMPILER [TRIALS]
# TRIALS is the number of files cut at random, for each of the four servers started together. With
# a compiler that contains AddressSanitizer, neither the memory nor the speed means anything.
set -u

compiler=$1
trials=${2:-500}
folder=build/lsp_$(basename "$compiler")
export PYTHONDONTWRITEBYTECODE=1 PYTHONIOENCODING=utf-8

rm -rf "$folder"
mkdir -p "$folder"
failures=0
python3 tests/lsp/protocol.py "$compiler" "$folder/protocol" || failures=1

processes=()
for seed in 1 2 3 4; do
    python3 tests/lsp/stress.py "$compiler" "$folder/cut_$seed" cut "$seed" "$trials" &
    processes+=($!)
done
for process in "${processes[@]}"; do
    wait "$process" || failures=1
done

case $compiler in
*asan*) ;;
*)
    python3 tests/lsp/stress.py "$compiler" "$folder/memory" memory || failures=1
    python3 tests/lsp/stress.py "$compiler" "$folder/speed" speed || failures=1
    ;;
esac

if [ "$failures" -ne 0 ]; then
    echo "FAILED: azur lsp"
    exit 1
fi
echo "OK: azur lsp"
