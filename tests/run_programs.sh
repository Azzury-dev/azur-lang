#!/bin/sh
# Rôle : tester le compilateur entier sur des fichiers .azr.
# Reçoit : la commande à lancer, par exemple build/azur ou valgrind build/azur.
# Produit : les différences trouvées, et le code de sortie 1 s'il y en a.
#
# tests/errors/NOM.azr doit échouer avec le message de NOM.expected.
# tests/trees/NOM.azr doit réussir et afficher l'arbre de NOM.expected.
# À lancer depuis la racine du projet : les messages contiennent le chemin.

failures=0

# check FICHIER CODE_ATTENDU CODE_OBTENU TEXTE_OBTENU
check() {
    # Valgrind renvoie 99 s'il trouve un problème, un plantage plus de 128.
    if [ "$3" -ne "$2" ]; then
        echo "ÉCHEC $1 : code de sortie $3 au lieu de $2"
        echo "$4"
        failures=$((failures + 1))
    elif ! echo "$4" | diff "${1%.azr}.expected" -; then
        echo "ÉCHEC $1 : texte différent"
        failures=$((failures + 1))
    fi
}

for source in tests/errors/*.azr; do
    actual=$("$@" "$source" 2>&1)
    check "$source" 1 $? "$actual"
done

for source in tests/trees/*.azr; do
    actual=$("$@" --tree "$source" 2>&1)
    check "$source" 0 $? "$actual"
done

if [ "$failures" -gt 0 ]; then
    echo "programmes : $failures échec(s)"
    exit 1
fi
echo "programmes : OK"
