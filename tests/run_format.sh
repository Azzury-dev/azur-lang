#!/bin/sh
# Rôle : tester azur fmt.
# Reçoit : le compilateur à tester, par exemple build/azur.
# Produit : les échecs, et le code de sortie 1 s'il y en a.
#
# tests/format/NOM.azr doit devenir NOM.expected. Puis, sur une copie de tous les fichiers
# .azr du projet : même arbre, une seconde mise en forme ne change rien, et le retrait de
# départ ne compte pas. azur fmt vérifie lui-même que les commentaires sont tous là.

compiler=$(pwd)/$1
directory=$(pwd)/build/format
rm -rf "$directory"
mkdir -p "$directory"
cp -r tests examples benchmarks runtime "$directory"
failures=0
count=0

fail() {
    echo "ÉCHEC $1 : $2"
    failures=$((failures + 1))
}

for source in tests/format/*.azr; do
    "$compiler" fmt "$directory/$source" || fail "$source" "code de sortie"
    diff "${source%.azr}.expected" "$directory/$source" || fail "$source" "texte différent"
done

cd "$directory" || exit 1
for source in $(find . -name '*.azr'); do
    cp "$source" original
    if ! "$compiler" fmt "$source" 2>erreurs; then
        # Fichier mal écrit : une erreur qui le dit, et rien d'autre.
        grep -q 'erreur E0' erreurs || fail "$source" "$(cat erreurs)"
        cmp -s "$source" original || fail "$source" "modifié malgré l'erreur"
        continue
    fi
    count=$((count + 1))
    cp "$source" formatted
    "$compiler" fmt "$source"
    cmp -s "$source" formatted || fail "$source" "la seconde fois change le fichier"

    "$compiler" --tree "$source" >after 2>&1
    cp original "$source"
    "$compiler" --tree "$source" >before 2>&1
    # Une erreur d'import contient une position, qui a pu changer.
    grep -q ': erreur E' before || cmp -s before after || fail "$source" "arbre différent"

    sed 's/^[ \t]*//' original >"$source"
    "$compiler" fmt "$source"
    cmp -s "$source" formatted || fail "$source" "le retrait de départ compte"
    cp formatted "$source"
done
[ "$count" -gt 100 ] || fail "liste des fichiers" "seulement $count"

# Un lien reste un lien, les droits restent les mêmes, et rien ne traîne.
mkdir disque
printf 'function main()\nprint(1)\nend' >disque/vrai.azr
chmod 750 disque/vrai.azr
ln -s vrai.azr disque/lien.azr
"$compiler" fmt disque/lien.azr
[ -L disque/lien.azr ] || fail "lien" "remplacé par un fichier"
[ "$(stat -c %a disque/vrai.azr)" = 750 ] || fail "droits" "changés"
[ "$("$compiler" run disque/vrai.azr)" = 1 ] || fail "lien" "programme abîmé"
[ "$(ls disque | wc -l)" = 2 ] || fail "dossier" "fichier temporaire oublié"
: >disque/vide.azr
"$compiler" fmt disque/vide.azr || fail "fichier vide" "refusé"
[ -s disque/vide.azr ] && fail "fichier vide" "rempli"
"$compiler" fmt disque/absent.azr 2>/dev/null && fail "fichier absent" "accepté"

if [ "$failures" -gt 0 ]; then
    echo "azur fmt : $failures échec(s)"
    exit 1
fi
echo "azur fmt : OK ($count fichiers)"
