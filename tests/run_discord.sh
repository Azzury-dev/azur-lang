#!/bin/sh
# Role: test the package discord and the bot of examples/discord_bot with an imitation of
#       Discord on this computer.
# Receives: the compiler to test, for example build/azur, then what to put in front of the
#           bot, for example valgrind and its options.
# Produces: the failures, and exit code 1 if there are any.

. tests/system.sh
compiler=$root/$1
shift
directory=$root/build/discord
rm -rf "$directory"
mkdir -p "$directory/examples"
cp -r packages "$directory"
cp -r examples/discord_bot "$directory/examples"
rm -rf "$directory/examples/discord_bot/pkg"
failures=0

python3 -B tests/discord/server.py "$directory/port" >"$directory/seen" 2>"$directory/errors" &
server=$!
trap 'kill "$server" 2>/dev/null' EXIT
tries=0
while [ ! -s "$directory/port" ] && [ "$tries" -lt 100 ]; do
    tries=$((tries + 1))
    sleep 0.1
done

export DISCORD_API="http://127.0.0.1:$(cat "$directory/port")"
export DISCORD_TOKEN=test-token
unset http_proxy HTTP_PROXY all_proxy ALL_PROXY
cd "$directory/examples/discord_bot" || exit 1
"$compiler" install >/dev/null || failures=1
"$compiler" build main.azr || failures=1
timeout 120 "$@" ./main >"$directory/printed" 2>&1
code=$?
cd - >/dev/null || exit 1

[ "$code" -eq 1 ] || { echo "FAILED: exit code $code"; failures=1; }
diff tests/discord/seen.expected "$directory/seen" || failures=1
diff tests/discord/printed.expected "$directory/printed" || failures=1
if grep -r "test-token" "$directory/printed" "$directory/examples"; then
    echo "FAILED: the token was printed or written"
    failures=1
fi
if [ -s "$directory/errors" ]; then
    cat "$directory/errors"
    failures=1
fi

if [ "$failures" -gt 0 ]; then
    echo "discord: FAILED"
    exit 1
fi
echo "discord: OK"
