#!/bin/sh
# Rôle : compiler tous les exemples de docs/guide-ia.md.
# Reçoit : le compilateur à tester, par exemple build/azur.
# Produit : les erreurs trouvées, et le code de sortie 1 s'il y en a.
#
# Chaque bloc ```lua du guide doit être un programme complet.

compiler=$1
directory=build/guide
rm -rf "$directory"
mkdir -p "$directory"

awk -v directory="$directory" '
    /^```lua$/ { count++; file = directory "/exemple" count ".azr"; next }
    /^```$/    { file = ""; next }
    file != "" { print > file }' docs/guide-ia.md

failures=0
count=0
for source in "$directory"/*.azr; do
    count=$((count + 1))
    if ! "$compiler" run "$source" </dev/null; then
        echo "ÉCHEC $source"
        failures=1
    fi >"$directory/sortie" 2>&1
    if [ "$failures" -ne 0 ]; then
        cat "$directory/sortie"
        exit 1
    fi
done
if [ "$count" -lt 3 ]; then
    echo "guide : ÉCHEC, exemples introuvables"
    exit 1
fi
echo "guide : OK ($count exemples)"
