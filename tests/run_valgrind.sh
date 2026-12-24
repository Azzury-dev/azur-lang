#!/bin/sh
# Rôle : chercher les fuites et accès invalides du compilateur avec Valgrind.
# Reçoit : rien, teste build/azur et build/test_lexer.
# Produit : les problèmes trouvés, et le code de sortie 1 s'il y en a.
#
# Seule la mémoire compte ici : make test vérifie déjà les résultats. Chaque
# lancement prend plusieurs secondes, car Valgrind doit lire tout LLVM. Ils sont
# donc faits en parallèle.
#
# azur run n'est pas testé : Valgrind ne sait pas lancer un programme dont le
# fichier est déjà supprimé. azur build passe par les mêmes fonctions.

directory=build/valgrind
rm -rf "$directory"
mkdir -p "$directory/logs"
# Copies, pour ne pas créer d'exécutables dans tests/.
cp -r tests/programs/*.azr tests/programs/modules "$directory"
cp -r tests/errors tests/format "$directory"

# Avec --quiet, un journal reste vide si tout va bien.
{
    echo "build/test_lexer"
    for source in tests/errors/*.azr tests/valid/*.azr; do
        echo "build/azur check $source"
    done
    for source in tests/json/*.azr; do
        echo "build/azur check $source --json"
    done
    for source in tests/trees/*.azr; do
        echo "build/azur --tree $source"
    done
    for source in "$directory"/*.azr; do
        echo "build/azur build $source"
    done
    for source in "$directory"/errors/*.azr "$directory"/format/*.azr; do
        echo "build/azur fmt $source"
    done
    echo "build/azur --llvm $directory/logic.azr"
    echo "build/azur build tests/absent.azr"
    echo "build/azur"
} | xargs -P "$(nproc)" -L 1 valgrind --quiet --leak-check=full \
    --show-leak-kinds=all --errors-for-leak-kinds=all --read-inline-info=no \
    --log-file="$directory/logs/%p" >/dev/null 2>&1

if [ -z "$(ls "$directory/logs")" ]; then
    echo "valgrind : ÉCHEC, il n'a pas démarré"
    exit 1
fi
if [ -n "$(cat "$directory"/logs/*)" ]; then
    cat "$directory"/logs/*
    echo "valgrind : ÉCHEC"
    exit 1
fi
echo "valgrind : OK ($(ls "$directory/logs" | wc -l) lancements)"
