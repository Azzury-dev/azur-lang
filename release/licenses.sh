#!/bin/sh
# Role: gather the licenses of what is published with azur and was not written by us.
# Receives: the folder to create.
# Produces: one text per project, and README.txt, which says where their sources are.
#
# A new DLL must be added here: the script fails if it does not know one.

set -e
folder=$1
mkdir -p "$folder"

# add NAME FILE...
add() {
    name=$1
    shift
    cat "$@" >"$folder/$name.txt"
    [ -s "$folder/$name.txt" ]
}

add curl build/curl/curl-*/COPYING
if [ "$OS" = Windows_NT ]; then
    for path in build/*.dll; do
        case ${path#build/} in
        libLLVM-*.dll | libffi-*.dll | libgcc_s_seh-1.dll | libiconv-2.dll | libstdc++-6.dll | \
            libwinpthread-1.dll | libxml2-*.dll | zlib1.dll | libz-1.dll | libzstd.dll) ;;
        *) echo "$path: add its license in release/licenses.sh" >&2 && exit 1 ;;
        esac
    done
    texts=$MINGW_PREFIX/share/licenses
    for name in llvm lld libgcc 'libstdc++' libwinpthread crt zlib zstd libxml2 libffi libiconv; do
        find "$texts/$name" -type f | sort | xargs -d '\n' cat >"$folder/$name.txt"
        [ -s "$folder/$name.txt" ]
    done
    # The exact versions, whose sources MSYS2 keeps.
    versions=$(for name in llvm lld libgcc libstdc++ libwinpthread crt zlib zstd libxml2 libffi \
        libiconv; do pacman -Q "mingw-w64-ucrt-x86_64-$name"; done)
    place="https://packages.msys2.org and https://repo.msys2.org/mingw/sources/"
else
    packages="llvm-23-dev libssl-dev zlib1g-dev libzstd-dev libstdc++-11-dev"
    for name in $packages; do
        add "${name%-dev}" "/usr/share/doc/$name/copyright"
    done
    cp /usr/share/common-licenses/GPL-3 "$folder/GPL-3.txt"
    cp /usr/share/common-licenses/Apache-2.0 "$folder/Apache-2.0.txt"
    versions=$(dpkg-query -W $packages)
    place="https://apt.llvm.org for LLVM, https://packages.ubuntu.com/jammy for the others"
fi

cat >"$folder/README.txt" <<END
azur is under the MIT license: see LICENSE. It is published with parts of other projects, each
under its own license, given in this folder. The programs that azur compiles contain some of
them: the C libraries of the system, and curl if they use std/http or std/websocket. These
licenses allow any use of your programs, sold or not.

The code of GCC (libgcc, libstdc++) comes with the GCC Runtime Library Exception. None of these
projects was modified.

Sources of these exact versions: $place
$(sed -n 's/^version=/curl /p' release/build_curl.sh), https://curl.se/download/
$versions
END
