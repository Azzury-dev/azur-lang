#!/bin/sh
# Role: check that a tag and the project agree on the version.
# Receives: nothing, or a tag such as v1.1.0 or v1.1.0-rc1.
# Produces: the name of the version, 1.1.0 or 1.1.0-rc1. Fails if the number written in
#           src/version.h or in the VS Code extension is not the one of the tag.

set -e
written=$(sed -n 's/^#define AZUR_VERSION "\(.*\)"/\1/p' src/version.h)
extension=$(sed -n 's/^  "version": "\(.*\)",/\1/p' editors/vscode/package.json)
name=${1#v}
name=${name:-$written}

if ! echo "$name" | grep -qxE '[0-9]+\.[0-9]+\.[0-9]+(-rc[0-9]+)?'; then
    echo "$1 is not a version: v1.2.3 or v1.2.3-rc1 is expected" >&2
    exit 1
fi
if [ "${name%-rc*}" != "$written" ] || [ "$extension" != "$written" ]; then
    echo "tag: $name, src/version.h: $written, editors/vscode/package.json: $extension" >&2
    exit 1
fi
echo "$name"
