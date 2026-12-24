#!/bin/sh
# Rôle : chercher les fuites et accès invalides des programmes compilés.
# Reçoit : le compilateur à tester, par exemple build/azur.
# Produit : les problèmes trouvés, et le code de sortie 1 s'il y en a.
#
# Un programme arrêté par une erreur ne libère pas sa mémoire, Linux s'en charge :
# pour lui, seuls les accès invalides comptent.

compiler=$1
directory=build/leaks
rm -rf "$directory"
mkdir -p "$directory/logs"
cp -r tests/programs/*.azr tests/programs/modules "$directory"

# Boucle séparée : dans celle d'après, à gauche d'un |, exit ne quitterait pas le
# script.
for source in "$directory"/*.azr; do
    "$compiler" build "$source" || exit 1
done

for source in "$directory"/*.azr; do
    program=${source%.azr}
    name=$(basename "$program")
    case $(tail -n 1 "tests/programs/$name.expected") in
    "[code 0]") echo "--leak-check=full $program" ;;
    *) echo "--leak-check=no $program" ;;
    esac
done | xargs -P "$(nproc)" -L 1 valgrind --quiet --show-leak-kinds=all \
    --errors-for-leak-kinds=all --log-file="$directory/logs/%p" >/dev/null 2>&1

# xargs donne une entrée vide : celui qui en lit une est relancé à part.
valgrind --quiet --leak-check=full --show-leak-kinds=all --errors-for-leak-kinds=all \
    --log-file="$directory/logs/%p" "$directory/input" un deux <"$0" >/dev/null 2>&1

if [ -z "$(ls "$directory/logs")" ]; then
    echo "mémoire des programmes : ÉCHEC, valgrind n'a pas démarré"
    exit 1
fi
if [ -n "$(cat "$directory"/logs/*)" ]; then
    cat "$directory"/logs/*
    echo "mémoire des programmes : ÉCHEC"
    exit 1
fi
echo "mémoire des programmes : OK ($(ls "$directory/logs" | wc -l) lancements)"
