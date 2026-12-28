#!/bin/sh
# Role: gather what azur.exe needs to link programs without MSYS2 nor a C compiler.
# Receives: the folder of azur.exe, for example build. To run in the UCRT64 terminal of MSYS2.
# Produces: in this folder, ld.lld.exe and the DLLs that it shares with azur.exe, and in its
#           folder lib, the files of MinGW-w64 that go into the programs.
#
# windows/libraries.txt contains the names of the libraries. For their licenses, see
# release/licenses.sh.

set -e
folder=$1
compiler=${CC:-gcc}
objdump=${OBJDUMP:-objdump}

# The DLLs that a file needs, except those of Windows, then those that these DLLs need.
copy_dlls() {
    for name in $("$objdump" -p "$1" | sed -n 's/^.*DLL Name: //p' | tr -d '\r'); do
        if [ -f "$MINGW_PREFIX/bin/$name" ] && [ ! -f "$folder/$name" ]; then
            cp "$MINGW_PREFIX/bin/$name" "$folder/$name"
            copy_dlls "$folder/$name"
        fi
    done
}

copy_library() {
    path=$("$compiler" -print-file-name="$1")
    [ -f "$path" ] || { echo "$1 not found" >&2; exit 1; }
    cp "$path" "$folder/lib/$1"
}

mkdir -p "$folder/lib"
cp "$MINGW_PREFIX/bin/ld.lld.exe" "$folder/"
copy_dlls "$folder/ld.lld.exe"

for name in crtbegin.o crtend.o $(sed '/^#/d; s/\(..*\)/lib\1.a/' windows/libraries.txt); do
    copy_library "$name"
done
# extern "c" designates the C library. On Windows, it is always linked: this name is enough.
rm -f "$folder/lib/libc.a"
ar rcs "$folder/lib/libc.a"
copy_library crt2.o # Last: make looks at this file to know if everything is there.
