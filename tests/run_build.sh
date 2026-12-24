#!/bin/sh
# Rôle : tester azur build, azur run et --llvm sur le disque.
# Reçoit : le compilateur à tester, par exemple build/azur.
# Produit : les échecs, et le code de sortie 1 s'il y en a.

directory=$(pwd)/build/tests
rm -rf "$directory"
mkdir -p "$directory/temporary" "$directory/source"
# azur doit y créer ses fichiers temporaires : on vérifie qu'il n'y reste rien.
export TMPDIR="$directory/temporary"
compiler=$1
failures=0

# expect DESCRIPTION OBTENU ATTENDU
expect() {
    if [ "$2" != "$3" ]; then
        echo "ÉCHEC $1 : attendu « $3 », obtenu « $2 »"
        failures=$((failures + 1))
    fi
}

write_program() {
    printf 'function main()\n  print(%s)\nend\n' "$2" >"$1"
}

# Des noms qu'un shell, cc ou ld pourraient mal comprendre.
for name in simple 'deux mots' "l'été" 'a"b' '$HOME' '`id`' 'x;exit 3' 'a&b|c' \
    '*' '-o' '@fichier' 'a%sb' '%s' 'a\b' 'point.point' '(a)' 'a,b' 'a
b'; do
    source="$directory/source/$name.azr"
    write_program "$source" 42
    expect "build $name" "$("$compiler" build "$source" 2>&1; echo $?)" 0
    expect "exécution $name" "$("$directory/source/$name" 2>&1; echo $?)" "42
0"
    expect "run $name" "$("$compiler" run "$source" 2>&1; echo $?)" "42
0"
done

# Mêmes risques avec un chemin relatif, qui commence vraiment par - ou @.
relative=$(pwd)/$compiler
for name in -o @fichier; do
    rm "$directory/source/$name"
    expect "build relatif $name" \
        "$(cd "$directory/source" && "$relative" build "$name.azr" 2>&1; echo $?)" 0
    expect "exécution relative $name" "$("$directory/source/$name")" 42
done

# Un second build remplace l'exécutable.
write_program "$directory/source/simple.azr" 43
"$compiler" build "$directory/source/simple.azr"
expect "second build" "$("$directory/source/simple")" 43

# Erreurs : pas d'exécutable, code 1.
write_program "$directory/source/faux.azr" inconnue
"$compiler" build "$directory/source/faux.azr" 2>/dev/null
expect "code d'un programme fautif" $? 1
expect "exécutable d'un programme fautif" "$(ls "$directory/source/faux" 2>/dev/null)" ""
write_program "$directory/source/sans_extension" 1
"$compiler" build "$directory/source/sans_extension" 2>/dev/null
expect "code sans extension .azr" $? 1
mkdir "$directory/source/dossier"
write_program "$directory/source/dossier.azr" 1
"$compiler" build "$directory/source/dossier.azr" 2>/dev/null
expect "code si le linker échoue" $? 1

# Un disque plein ne doit pas passer inaperçu.
"$directory/source/simple" >/dev/full 2>/dev/null
expect "code si la sortie est pleine" $? 1

expect "--llvm montre main" \
    "$("$compiler" --llvm "$directory/source/simple.azr" | grep -c 'define internal void @azur_fn_main')" 1
expect "fichiers temporaires" "$(ls -A "$TMPDIR")" ""

# extern avec une bibliothèque à nous, hors des dossiers habituels du linker.
cat >"$directory/essai.c" <<'FIN'
#include <stdbool.h>
#include <stdint.h>
bool inverser(bool valeur) { return !valeur; }
int64_t compter(bool a, bool b, int64_t n) { return a * 100 + b * 10 + n; }
double moyenne(double a, double b) { return (a + b) / 2; }
FIN
cc -c "$directory/essai.c" -o "$directory/essai.o"
ar rcs "$directory/libessai.a" "$directory/essai.o"
cat >"$directory/source/extern.azr" <<'FIN'
extern "essai" function inverser(valeur: bool): bool
extern "essai" function compter(a: bool, b: bool, n: int): int
extern "essai" function moyenne(a: float, b: float): float
function main()
  for i = 1, 2 do
    print(inverser(i % 2 ~= 0))
    print(compter(i % 2 ~= 0, inverser(i % 2 ~= 0), i))
  end
  print(moyenne(1.0, 2.0))
end
FIN
expect "bibliothèque C" "$(LIBRARY_PATH="$directory" "$compiler" run "$directory/source/extern.azr" 2>&1)" \
    "false
101
true
12
1.5"
"$compiler" build "$directory/source/extern.azr" 2>/dev/null
expect "bibliothèque C absente" $? 1

# Entrée standard : lignes vides, dernière ligne sans retour, longue ligne, fin.
cat >"$directory/source/entree.azr" <<'FIN'
function main()
  local nombre = 0
  local ligne = read_line()
  while ligne ~= nil do
    nombre = nombre + 1
    print(string(nombre) .. ":" .. string(#ligne) .. ":" .. ligne:sub(1, 5))
    ligne = read_line()
  end
  print(read_line() == nil)
end
FIN
"$compiler" build "$directory/source/entree.azr"
expect "lignes lues" "$(printf 'un\n\n%0200d\nété' 0 | "$directory/source/entree")" "1:2:un
2:0:
3:200:00000
4:5:été
true"
expect "entrée vide" "$("$directory/source/entree" </dev/null)" true
expect "entrée avec run" "$(echo un | "$compiler" run "$directory/source/entree.azr")" "1:2:un
true"

# Arguments du programme.
cat >"$directory/source/arguments.azr" <<'FIN'
function main()
  local arguments = program_args()
  print(string(#arguments) .. "[" .. arguments:join("][") .. "]")
end
FIN
"$compiler" build "$directory/source/arguments.azr"
expect "sans argument" "$("$directory/source/arguments")" "0[]"
expect "avec arguments" "$("$directory/source/arguments" 'a b' '' --json)" "3[a b][][--json]"
expect "arguments avec run" "$("$compiler" run "$directory/source/arguments.azr" x --json)" "2[x][--json]"
"$compiler" build "$directory/source/arguments.azr" de_trop 2>/dev/null
expect "build avec un argument de trop" $? 1

# Récursion infinie : un message, code 1, et aucun print perdu. n est le dernier nombre
# affiché : il doit être égal au nombre de lignes.
cat >"$directory/source/infini.azr" <<'FIN'
function descendre(n: int): int
  local textes = { string(n) }
  print(textes:join(""))
  return descendre(n + 1) + #textes
end
function main()
  print(descendre(1))
end
FIN
"$compiler" build "$directory/source/infini.azr"
cat >"$directory/source/boucle.azr" <<'FIN'
function f(n: int): int
  return g(n)
end
function g(n: int): int
  return f(n)
end
function main()
  print("avant")
  print(f(1))
end
FIN
"$compiler" build "$directory/source/boucle.azr"
expect "récursion infinie en fin de fonction" \
    "$(timeout 10 "$directory/source/boucle" 2>&1; echo $?)" "avant
azur: erreur E0210 : trop d'appels imbriqués, sans doute une récursion infinie
1"
for size in 256 1000 8192; do
    message=$(ulimit -s $size; "$directory/source/infini" 2>&1 >"$directory/infini.txt"; echo "$?")
    expect "récursion infinie, pile de $size Ko" "$message" \
        "azur: erreur E0210 : trop d'appels imbriqués, sans doute une récursion infinie
1"
    expect "print avant la récursion infinie, $size Ko" \
        "$(tail -n 1 "$directory/infini.txt")" "$(wc -l <"$directory/infini.txt")"
done

# --release retire les contrats, mais pas les autres contrôles.
cat >"$directory/source/contrat.azr" <<'FIN'
function f(n: int): int
  requires n > 0
  return 10 // n
end
function main()
  print(f(-1))
  print(f(0))
end
FIN
"$compiler" build "$directory/source/contrat.azr"
expect "contrat" "$("$directory/source/contrat" 2>&1 | grep -c 'E0212')" 1
"$compiler" build "$directory/source/contrat.azr" --release
expect "contrat avec --release" "$("$directory/source/contrat" 2>&1 | sed 's/.*erreur //')" "-10
E0202 : division par zéro"

# Les exemples et les programmes comparatifs doivent rester valables.
for source in examples/*.azr benchmarks/*.azr; do
    expect "check $source" "$("$compiler" check "$source" 2>&1; echo $?)" 0
done

# Une sortie impossible à écrire est un échec, pas un succès.
write_program "$directory/source/full.azr" 42
for arguments in "check $directory/source/full.azr --json" "--tree $directory/source/full.azr"; do
    # Sans guillemets : le chemin de build/tests ne doit pas contenir d'espace.
    $compiler $arguments >/dev/full 2>/dev/null
    expect "sortie pleine : $arguments" "$?" 1
done

if [ "$failures" -gt 0 ]; then
    echo "build et run : $failures échec(s)"
    exit 1
fi
echo "build et run : OK"
