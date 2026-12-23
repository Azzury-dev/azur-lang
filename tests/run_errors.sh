#!/bin/sh
# Rôle : vérifier les messages d'erreur du compilateur.
# Reçoit : la commande à lancer, par exemple build/azur ou valgrind build/azur.
# Produit : les différences trouvées, et le code de sortie 1 s'il y en a.
#
# Chaque tests/errors/NOM.azr doit échouer avec le texte de NOM.expected.
# À lancer depuis la racine du projet : les messages contiennent le chemin.

failures=0
for source in tests/errors/*.azr; do
    actual=$("$@" "$source" 2>&1 >/dev/null)
    status=$?

    # Valgrind renvoie 99 s'il trouve un problème : seul 1 est normal ici.
    if [ "$status" -ne 1 ]; then
        echo "ÉCHEC $source : code de sortie $status au lieu de 1"
        echo "$actual"
        failures=$((failures + 1))
    elif ! echo "$actual" | diff "${source%.azr}.expected" -; then
        echo "ÉCHEC $source : message différent"
        failures=$((failures + 1))
    fi
done

if [ "$failures" -gt 0 ]; then
    echo "messages d'erreur : $failures échec(s)"
    exit 1
fi
echo "messages d'erreur : OK"
