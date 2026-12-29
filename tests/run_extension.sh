#!/usr/bin/env bash
# Tests the VS Code extension without VS Code. Usage: tests/run_extension.sh COMPILER
set -u

# Windows often has node.exe without MSYS2 knowing it.
node=$(command -v node || command -v "/c/Program Files/nodejs/node.exe")
if [ -z "$node" ]; then
    if [ "${CI:-}" = true ]; then
        echo "FAILED: node is missing"
        exit 1
    fi
    echo "Left out: the VS Code extension, node is missing"
    exit 0
fi
"$node" tests/lsp/extension.js "$1" build/extension_test
