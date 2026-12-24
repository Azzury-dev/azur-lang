#!/bin/sh
# Rôle : vérifier qu'un programme trop profond donne une erreur, sans planter.
# Reçoit : le compilateur à tester, par exemple build/azur.
# Produit : les échecs, et le code de sortie 1 s'il y en a.
#
# Les programmes sont fabriqués ici : ils seraient illisibles dans un fichier.

source=build/depth.azr
compiler=$1
failures=0

repeat() {
    awk -v text="$1" -v count="$2" \
        'BEGIN { for (i = 0; i < count; i++) printf "%s", text }'
}

# Écrit dans $source un programme de forme $1 et de profondeur $2.
write_program() {
    {
        echo "function main()"
        case $1 in
        parentheses) echo "local x = $(repeat '(' "$2")1$(repeat ')' "$2")" ;;
        unary)       echo "local x = $(repeat '- ' "$2")1" ;;
        chain)       echo "local x = 1$(repeat ' + 1' "$2")" ;;
        calls)       echo "local x = $(repeat 'f(' "$2")1$(repeat ')' "$2")" ;;
        blocks)      echo "$(repeat 'while true do ' "$2")$(repeat 'end ' "$2")" ;;
        fields)      echo "local x = a$(repeat '.b' "$2")" ;;
        methods)     echo "local x = a$(repeat ':b()' "$2")" ;;
        indexes)     echo "local x = $(repeat 'a[' "$2")1$(repeat ']' "$2")" ;;
        types)       echo "local x: $(repeat '{' "$2")int$(repeat '}' "$2") = 1" ;;
        optionals)   echo "local x: int$(repeat '?' "$2") = 1" ;;
        tables)      echo "local x = $(repeat '{ ' "$2")$(repeat ' }' "$2")" ;;
        elseif)      echo "if true then $(repeat 'elseif true then ' "$2")end" ;;
        # Chaînes de 900 dans des parenthèses : chaque mesure prise seule
        # est sous la limite, mais l'arbre total est trop haut.
        mixed)       echo "local x = $(repeat '(' "$2")1$(repeat "$(repeat ' + 1' 900))" "$2")" ;;
        esac
        echo "end"
    } >"$source"
}

# check FORME PROFONDEUR CODE_ATTENDU
check() {
    shape=$1 depth=$2 expected=$3
    write_program "$shape" "$depth"
    actual=$("$compiler" --tree "$source" 2>&1 >/dev/null)
    status=$?

    if [ "$status" -ne "$expected" ]; then
        echo "ÉCHEC $shape $depth : code de sortie $status au lieu de $expected"
        failures=$((failures + 1))
    elif [ "$expected" -eq 1 ] && ! echo "$actual" | grep -q "erreur E0019"; then
        echo "ÉCHEC $shape $depth : E0019 attendu, obtenu $actual"
        failures=$((failures + 1))
    fi
}

for shape in parentheses unary chain calls blocks fields methods indexes types tables elseif; do
    check "$shape" 900 0
    check "$shape" 1001 1
    check "$shape" 100000 1
done
# Une suite de ? s'arrête au troisième, sans récursion.
write_program optionals 100000
"$compiler" --tree "$source" 2>&1 | grep -q "erreur E0010" || {
    echo "ÉCHEC optionals : E0010 attendu"
    failures=$((failures + 1))
}
check mixed 1 0
check mixed 50 1

# Le générateur parcourt aussi l'arbre : il doit accepter ce que le parser accepte.
for shape in parentheses unary chain elseif; do
    write_program "$shape" 900
    "$compiler" run "$source"
    status=$?
    if [ "$status" -ne 0 ]; then
        echo "ÉCHEC run $shape 900 : code de sortie $status"
        failures=$((failures + 1))
    fi
done

if [ "$failures" -gt 0 ]; then
    echo "profondeur : $failures échec(s)"
    exit 1
fi
echo "profondeur : OK"
