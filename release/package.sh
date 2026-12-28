#!/bin/sh
# Role: make the archive that users download, from what make has just built.
# Receives: the name of the version, for example 1.1.0-rc1. On Windows, to run in the UCRT64
#           terminal of MSYS2. On Linux, in an old distribution: see .github/workflows/tests.yml.
# Produces: in build/release, azur-VERSION-linux-x64.tar.gz, or azur-VERSION-windows-x64.zip and
#           azur-VERSION-windows-x64-setup.exe.

set -e
version=${1:?the name of the version is missing}
folder=build/package/azur
rm -rf build/package
mkdir -p "$folder" build/release

if [ "$OS" = Windows_NT ]; then
    exe=.exe
    cp build/ld.lld.exe build/*.dll "$folder"
else
    exe=
fi
cp -r "build/azur$exe" build/runtime.o build/library.a build/prelude.azr build/std build/lib \
    LICENSE "$folder"
strip "$folder/azur$exe"
strip --strip-debug "$folder/runtime.o" "$folder/library.a"
release/licenses.sh "$folder/licenses"

if [ "$OS" = Windows_NT ]; then
    archive=azur-$version-windows-x64
    rm -f "build/release/$archive.zip"
    (cd build/package && python3 -m zipfile -c "../release/$archive.zip" azur)
    # The options of this program start with /, that MSYS2 would take for a path.
    MSYS2_ARG_CONV_EXCL='*' "${ISCC:-/c/Program Files (x86)/Inno Setup 6/ISCC.exe}" /Qp \
        "/DVersion=$version" "/F$archive-setup" windows/setup.iss
else
    tar -czf "build/release/azur-$version-linux-x64.tar.gz" --sort=name --owner=0 --group=0 \
        -C build/package azur
fi
ls -l build/release
