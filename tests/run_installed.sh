#!/bin/sh
# Role: test the published archive of Linux as a user has it, on a computer without LLVM nor
#       libcurl.
# Receives: the .tar.gz file.
# Produces: the failures, and exit code 1 if there are any.

set -e
folder=build/installed
rm -rf "$folder"
mkdir -p "$folder"
tar -xzf "$1" -C "$folder"
azur=$folder/azur/azur

if ldd "$azur" | grep -E 'not found|LLVM|curl|stdc'; then
    echo "installed azur: FAILED, a library is missing or should be inside"
    exit 1
fi
[ -s "$folder/azur/licenses/README.txt" ]

tests/run_programs.sh "$azur"
tests/run_depth.sh "$azur"
PUBLISHED=yes tests/run_build.sh "$azur"
tests/run_format.sh "$azur"
tests/run_packages.sh "$azur"
tests/run_network.sh "$azur"
tests/run_discord.sh "$azur"
tests/run_guide.sh "$azur"

# With the real certificates of this computer.
cat >"$folder/https.azr" <<'END'
import "std/http" as http
function main()
  print(http.get("https://github.com/").status)
  local ok = pcall(http.get, "https://self-signed.badssl.com/")
  print(ok)
end
END
answer=$("$azur" run "$folder/https.azr" 2>&1)
if [ "$answer" != "200
false" ]; then
    echo "installed azur: FAILED, https: $answer"
    exit 1
fi
echo "installed azur: OK"
