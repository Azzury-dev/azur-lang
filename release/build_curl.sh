#!/bin/sh
# Role: build the libcurl that goes with the published azur.
# Receives: the folder where to work, for example build/curl.
# Produces: FOLDER/libcurl.a, with everything it needs inside, and FOLDER/include.
#
# A program that uses std/http then runs on a computer without libcurl. Only HTTP and WebSocket
# are kept. On Windows, the certificates and the encryption are those of the system. On Linux,
# they are those of OpenSSL, linked statically.
#
# To change version: write it below, with the fingerprint given by
# sha256sum curl-VERSION.tar.xz. Compare the files of curl.se and of GitHub.

set -e
version=8.24.0
fingerprint=fc2186817a3966cc99567da5d7284bcd5ed0538d654a634f666ebeeeebe4b174

mkdir -p "$1"
cd "$1"
archive=curl-$version.tar.xz
if [ ! -f "$archive" ]; then
    curl -sSfL --retry 3 -o "$archive" "https://curl.se/download/$archive"
fi
echo "$fingerprint  $archive" | sha256sum -c - >/dev/null
rm -rf "curl-$version" out include libcurl.a
tar -xf "$archive"

# compiler prints the path of a library that it knows.
compiler=${CC:-gcc}
library() {
    path=$($compiler -print-file-name="$1")
    [ -f "$path" ] || { echo "$1 not found" >&2; exit 1; }
    # ar does not like the \ of Windows, nor the letter of a disk.
    if command -v cygpath >/dev/null; then cygpath -u "$path"; else echo "$path"; fi
}

if [ "$SYSTEM" = windows ]; then
    set -- -DCURL_USE_SCHANNEL=ON -DCURL_TARGET_WINDOWS_VERSION=0x0A00
    others="libz.a"
else
    set -- -DCURL_USE_OPENSSL=ON -DCURL_CA_BUNDLE=none -DCURL_CA_PATH=none \
        -DOPENSSL_USE_STATIC_LIBS=ON
    others="libz.a libssl.a libcrypto.a"
fi
for name in DICT FILE FTP GOPHER IMAP IPFS LDAP LDAPS MQTT POP3 RTSP SMTP TELNET TFTP \
    OPENSSL_AUTO_LOAD_CONFIG; do
    set -- "$@" "-DCURL_DISABLE_$name=ON"
done
# CMAKE_OPTIONS is for a compiler that builds for another system.
cmake -G Ninja -S "curl-$version" -B out "$@" $CMAKE_OPTIONS \
    -DCMAKE_C_COMPILER="$compiler" -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_C_FLAGS="-ffunction-sections -fdata-sections -fPIC" \
    -DBUILD_SHARED_LIBS=OFF -DBUILD_STATIC_LIBS=ON -DBUILD_CURL_EXE=OFF -DBUILD_TESTING=OFF \
    -DBUILD_LIBCURL_DOCS=OFF -DBUILD_MISC_DOCS=OFF -DENABLE_CURL_MANUAL=OFF \
    -DCURL_ZLIB=ON -DCURL_BROTLI=OFF -DCURL_ZSTD=OFF -DUSE_NGHTTP2=OFF \
    -DCURL_USE_LIBPSL=OFF -DCURL_USE_LIBSSH2=OFF -DUSE_LIBIDN2=OFF >cmake.log ||
    { cat cmake.log; exit 1; }
cmake --build out >build.log || { cat build.log; exit 1; }

# One archive with all of them: the programs only ask for -lcurl.
{
    echo "create libcurl.a"
    echo "addlib out/lib/libcurl.a"
    for name in $others; do
        cp "$(library "$name")" "out/$name"
        echo "addlib out/$name"
    done
    echo "save"
    echo "end"
} | ${AR:-ar} -M
cp -r "curl-$version/include" include
