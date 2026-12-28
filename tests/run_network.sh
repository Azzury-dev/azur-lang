#!/bin/sh
# Role: test std/http and std/websocket with a server on this computer.
# Receives: the compiler to test, for example build/azur, then what to put in front of the
#           programs, for example valgrind and its options.
# Produces: the failures, and exit code 1 if there are any.

. tests/system.sh
compiler=$1
shift
directory=build/network
rm -rf "$directory"
mkdir -p "$directory"
failures=0

python3 -B tests/network/server.py "$directory/port" 2>"$directory/server_errors" &
servers=$!
# A certificate of a moment, never the same, that no computer trusts.
openssl req -x509 -newkey rsa:2048 -nodes -days 2 -subj /CN=127.0.0.1 \
    -addext subjectAltName=IP:127.0.0.1 -keyout "$directory/key.pem" \
    -out "$directory/certificate.pem" 2>/dev/null
cat "$directory/key.pem" >>"$directory/certificate.pem"
python3 -B tests/network/server.py "$directory/port_https" "$directory/certificate.pem" \
    2>"$directory/https_errors" &
servers="$servers $!"
trap 'kill $servers 2>/dev/null' EXIT
tries=0
while [ ! -s "$directory/port" ] || [ ! -s "$directory/port_https" ]; do
    tries=$((tries + 1))
    if [ "$tries" -gt 100 ]; then
        echo "network: the server does not start"
        cat "$directory/server_errors" "$directory/https_errors"
        exit 1
    fi
    sleep 0.1
done

for source in tests/network/*.azr; do
    name=$(basename "$source" .azr)
    cp "$source" "$directory/"
    "$compiler" build "$directory/$name.azr" || failures=$((failures + 1))
    # A proxy set on this computer must not receive these requests.
    env -u http_proxy -u HTTP_PROXY -u all_proxy -u ALL_PROXY \
        "$@" "$directory/$name" "$(cat "$directory/port")" "$(cat "$directory/port_https")" \
        >"$directory/$name.actual" 2>&1
    echo "[code $?]" >>"$directory/$name.actual"
    diff "${source%.azr}.expected" "$directory/$name.actual" || {
        echo "FAILED $source"
        failures=$((failures + 1))
    }
done
if [ -s "$directory/server_errors" ]; then
    echo "FAILED: error in the server"
    cat "$directory/server_errors"
    failures=$((failures + 1))
fi

if [ "$failures" -gt 0 ]; then
    echo "network: $failures failure(s)"
    exit 1
fi
echo "network: OK"
