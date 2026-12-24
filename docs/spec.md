# Azur : spécification du langage

23 déc. 2026 · @Azzury

Azur est un langage à la syntaxe proche de Lua, typé par défaut et compilé en binaire natif. Il vise les jeux, la performance et le code écrit par des IA. Les fichiers portent l’extension `.azr`.

## Objectifs

Azur doit être presque aussi simple que Lua, avec une vitesse située entre Go et Rust.

- **Vitesse** : bien plus rapide que Python sur du calcul, proche de Rust dans les meilleurs cas.
- **Écriture** : plus rapide à écrire que Rust, pour un humain comme pour une IA.
- **Évolution** : un noyau petit, facile à modifier.

## Décisions

Ces choix sont fixés. Les détails encore proposés sont regroupés dans les questions ouvertes.

| Sujet | Choix |
| --- | --- |
| Sortie | Binaire natif via LLVM, puis transpileur Luau séparé |
| Plateforme | Linux d’abord, Windows ensuite |
| Compilateur | Écrit en C avec LLVM, puis réécrit en Azur |
| Syntaxe | Style Lua, une seule façon d’écrire chaque chose |
| Types | Typé par défaut avec inférence, `any` explicite |
| Nil | Interdit, sauf si le type finit par `?` |
| Tables | Table avec un type déclaré : struct. Table `any` : dynamique |
| Tableaux | Commencent à 1 |
| Variables | `local` obligatoire, aucune globale |
| Erreurs | `error` et `pcall` |
| Contrats | `requires` et `ensures`, vérifiés à l’exécution |
| Diagnostics | Erreurs de compilation disponibles en JSON |
| Concurrence | Coroutines, après la v0 |

## Syntaxe

Un programme démarre par la fonction `main`. Les blocs se ferment par `end`, sans point-virgule.

```lua
-- commentaire
function carre(n: int): int
  return n * n
end

function main()
  local total = 0

  for i = 1, 10 do
    if i % 2 == 0 then
      total = total + carre(i)
    elseif i == 9 then
      break
    end
  end

  while total > 100 do
    total = total - 10
  end

  print(total)
end
```

Pour garder une seule écriture possible :

- Les chaînes utilisent uniquement les guillemets doubles.
- Les appels ont toujours des parenthèses : `print("salut")`, jamais `print "salut"`.
- Les paramètres et le retour d’une fonction sont toujours typés.
- `azur fmt` impose la mise en forme, sans option.

Affecter une variable jamais déclarée est une erreur de compilation. Un `local` placé en haut d’un fichier est visible dans tout ce fichier.

## Types

Le type d’une variable locale est déduit de sa valeur, et il ne change plus ensuite.

| Type | Contenu | Exemple |
| --- | --- | --- |
| `int` | Entier signé 64 bits | `42` |
| `float` | Flottant 64 bits | `3.14` |
| `bool` | Vrai ou faux | `true` |
| `string` | Texte UTF-8 non modifiable | `"Azur"` |
| `T?` | Une valeur de type T, ou `nil` | `string?` |
| `any` | Type connu seulement à l’exécution | `local x: any = 5` |

Une valeur `T?` doit être testée avant usage. Dans le `if`, le compilateur sait qu’elle n’est plus `nil`.

```lua
local pseudo: string? = chercherPseudo(12)

if pseudo ~= nil then
  print(pseudo)
end
```

Aucune conversion n’est automatique entre `int` et `float` : il faut écrire `float(n)` ou `int(x)`. L’opérateur `/` donne un `float`, `//` donne une division entière.

`any` coûte plus cher, car chaque opération vérifie le type à l’exécution.

## Tables et mémoire

La table reste la seule structure de données, mais son type décide de sa forme en mémoire.

| Écriture | Forme compilée | Accès |
| --- | --- | --- |
| `{ nom: string, pv: int }` | Struct | Position fixe, le plus rapide |
| `{int}` | Tableau contigu, à partir de 1 | Direct, hors limites : erreur |
| `{[string]: int}` | Table de hachage | Renvoie `int?` |
| `any` | Table dynamique | Le plus lent |

```lua
type Joueur = { nom: string, pv: int }

function Joueur.soigner(self: Joueur, soin: int)
  self.pv = self.pv + soin
end

function main()
  local bob: Joueur = { nom = "Bob", pv = 50 }
  bob:soigner(20)

  local scores: {int} = { 10, 20, 30 }
  print(scores[1])  -- 10
end
```

Une table est passée par référence : la modifier dans une fonction la modifie partout.

La mémoire utilise le comptage de références. Une table est libérée dès que plus rien ne la désigne, sans pause.

Deux tables qui se désignent l’une l’autre ne seraient jamais libérées. Le mot-clé `weak` marque la référence qui ne compte pas :

```lua
type Noeud = { valeur: int, enfants: {Noeud}, weak parent: Noeud? }
```

### Méthodes sur les types de base

Une méthode peut s’ajouter à n’importe quel type, y compris `string` ou `{int}`, directement en Azur :

```lua
function {int}.somme(self: {int}): int
  local total = 0
  for i = 1, #self do
    total = total + self[i]
  end
  return total
end
```

Elle s’appelle ensuite avec `scores:somme()`. La bibliothèque standard est écrite en Azur autant que possible, avec un seul nom par opération.

## Erreurs et contrats

`error` interrompt la fonction en cours, `pcall` rattrape l’erreur. Une erreur jamais rattrapée arrête le programme avec le fichier et la ligne.

`pcall` renvoie trois valeurs : le succès, le résultat (`T?`) et le message (`string?`).

```lua
local ok, reste, message = pcall(retirer, 50, 100)

if not ok then
  print(message)
end
```

Un contrat décrit ce qu’une fonction exige et ce qu’elle garantit. Il se place entre la signature et le corps.

```lua
function retirer(solde: int, montant: int): int
  requires montant > 0 and montant <= solde
  ensures result >= 0
  return solde - montant
end
```

- `requires` est testé à l’entrée de la fonction.
- `ensures` est testé juste avant le retour, où `result` désigne la valeur renvoyée.
- Un contrat non respecté déclenche une `error` qui cite la condition.
- Les contrats sont actifs par défaut et retirés avec `--release`.

## Modules

Un fichier est un module. Tout y est privé, sauf ce qui est marqué `export`.

```lua
-- joueur.azr
export type Joueur = { nom: string, pv: int }

export function creer(nom: string): Joueur
  return { nom = nom, pv = 100 }
end
```

```lua
-- main.azr
import "joueur" as joueur

function main()
  local bob = joueur.creer("Bob")
  print(bob.nom)
end
```

Les imports se placent en haut du fichier. Deux modules qui s’importent l’un l’autre provoquent une erreur de compilation.

## Bibliothèques C

Azur appelle une bibliothèque C existante avec `extern`, sans code intermédiaire. SQLite, raylib ou curl deviennent ainsi utilisables.

```lua
extern "raylib" function InitWindow(largeur: c_int, hauteur: c_int, titre: c_string)
```

Les types `c_int` et `c_string` suivent les tailles du C, car un `int` Azur fait 64 bits. Azur ne garantit pas la sûreté du code appelé.

## Compilateur

Le compilateur transforme un fichier `.azr` en exécutable en cinq passes :

1. **Lexer** : découpe le texte en jetons.
2. **Parser** : construit l’arbre du programme.
3. **Vérificateur** : résout les noms, déduit et contrôle les types.
4. **Générateur** : produit le code LLVM, qui l’optimise.
5. **Linker** : assemble le code et le runtime d’Azur en exécutable.

Le runtime, écrit en C, contient la mémoire, les chaînes, les tables et `print`. Le code propre à Windows ou Linux tient dans un seul fichier.

L’environnement de développement est Linux, avec GCC et LLVM. Les versions Windows seront produites depuis Linux avec MinGW-w64.

| Commande | Effet |
| --- | --- |
| `azur build main.azr` | Crée l’exécutable `main`, à côté du source |
| `azur build main.azr --release` | Optimise et retire les contrats |
| `azur run main.azr` | Compile puis lance, et renvoie le code de sortie du programme |
| `azur check main.azr` | Vérifie sans compiler |
| `azur check main.azr --json` | Vérifie sans compiler, erreurs en JSON |
| `azur fmt main.azr` | Met en forme le fichier |
| `azur --llvm main.azr` | Affiche le code LLVM généré, avant optimisation |
| `azur --tree main.azr` | Affiche l’arbre du programme sans vérifier les types, pour comprendre ou déboguer |

Chaque erreur a un code stable, une position et, si possible, une correction :

```json
{
  "code": "E0101",
  "message": "variable inconnue : scroe",
  "file": "main.azr",
  "line": 4,
  "column": 3,
  "suggestion": "score"
}
```

`azur check main.azr --json` écrit sur la sortie standard un tableau de ces erreurs, une par ligne, ou `[]` s’il n’y en a pas. `suggestion` est absente quand il n’y en a pas. Le code de sortie est `0` sans erreur, `1` sinon. Un fichier illisible donne une erreur à la ligne 0.

### Compilation rapide

`azur build` et `azur run` limitent les optimisations pour compiler vite. Les optimisations lourdes sont réservées à `--release`.

### Guide pour les IA

Un guide court résume la syntaxe, les types et les pièges pour quelqu’un qui connaît Lua. Il est fourni à l’IA à chaque session, et ses exemples sont compilés par les tests.

## Étapes de réalisation

Chaque version doit compiler de vrais programmes avant de passer à la suivante.

1. **v0** : `int`, `bool`, `local`, fonctions, `if`, `while`, `print` d’un entier. Test final : un Fibonacci récursif compilé en exécutable Linux.
2. **v0.1** : `float`, `string`, `for`, erreurs en JSON.
3. **v0.2** : structs, tableaux, méthodes, comptage de références, libs C, `T?`.
4. **v0.3** : `error`, `pcall`, contrats, modules.
5. **v0.4** : dictionnaires, `any`, `weak`, `azur fmt`.
6. **v0.5** : projet en anglais, fonctions comme valeurs, fonctions anonymes avec capture, bibliothèque standard, `+= -= *= ..=`, textes avec valeurs `` `Bob has {hp} HP` ``.
7. **v0.6** : packages : `azur init`, `add`, `remove`, `install`, `update`, fichier de projet et fichier de verrouillage.
8. **v0.7** : pointeurs opaques et fonctions Azur passées au C, coroutines, `std/http` et `std/websocket`.
9. **v0.8** : `make install`, README, extension VS Code, tests automatiques sur GitHub.
10. **v1.0-rc1** : package Discord et bot de démonstration, second test avec une IA, relecture complète, liste de ce qui sera figé.
11. **v1** : après l’essai réel de Robin.
12. **Ensuite** : Windows, transpileur Luau pour Roblox, puis compilateur réécrit en Azur, capable de se compiler lui-même.

### Détails de la v0

La v0.1 étend certaines de ces règles à `float` et `string` : voir la section suivante.

- **Opérateurs** : `+ - * // %`, le moins unaire `-x`, `== ~= < <= > >=`, `and or not`.
- **Priorités**, de la plus faible à la plus forte, comme en Lua : `or`, puis `and`, puis les comparaisons, puis `+ -`, puis `* // %`, puis `not` et le moins unaire. `not a == b` signifie donc `(not a) == b`.
- **Associativité** : à priorité égale, on calcule de gauche à droite. `1 - 2 - 3` signifie `(1 - 2) - 3`.
- **Variables** : `local` demande toujours une valeur. Le type est facultatif : `local x: int = 5`.
- **`return`** : toujours en dernier dans son bloc, avec ou sans valeur.
- **Instructions** : seul un appel de fonction peut servir d’instruction, pas une expression comme `x + 1`.
- **Portée** : une variable est visible jusqu’à la fin de son bloc. La redéclarer dans le même bloc est une erreur, dans un bloc intérieur c’est permis. Les paramètres font partie du même bloc que le corps de la fonction.
- **Types** : le type d’une variable ne change jamais. `+ - * // %` et `< <= > >=` demandent deux `int`. `==` et `~=` demandent deux valeurs du même type. Les conditions de `if` et `while` sont des `bool`.
- **`not a == b` avec des `int`** : erreur qui propose `not (a == b)` ou `a ~= b`. Même chose avec les autres comparaisons.
- **Fonctions** : on peut appeler une fonction avant sa définition. Deux fonctions ne peuvent pas avoir le même nom, et `print` ne peut pas être redéfinie. Une variable ou un paramètre ne peut pas porter le nom d’une fonction du fichier, ni `print`.
- **`main`** : obligatoire, sans paramètre ni type de retour.
- **Fonction sans type de retour** : elle ne renvoie rien. Utiliser son résultat est une erreur, `return` seul y est permis.
- **Fonction avec un type de retour** : chaque chemin doit finir par un `return` avec une valeur. Un `while` ne compte jamais comme un chemin sûr, même `while true`.
- **Résultat ignoré** : appeler une fonction sans utiliser sa valeur est permis.
- **Plusieurs erreurs** : les erreurs de noms et de types sont signalées ensemble. Une expression fautive ne provoque pas d’autres erreurs plus loin. Un nom inconnu est accompagné du nom le plus proche, s’il y en a un.
- **Profondeur** : au plus 1000 niveaux de parenthèses, de blocs, de `elseif` ou d’opérations enchaînées comme `1 + 1 + 1`. Au-delà, erreur de compilation.
- **Division entière** : `//` arrondit vers le bas, comme en Lua. `-7 // 2` donne `-4`.
- **Division par zéro** : avec `//` comme avec `%`, le programme s’arrête avec l’erreur E0202.
- **Dépassement d’un `int`** : le programme s’arrête toujours avec l’erreur E0201. Cela concerne `+ - *`, le moins unaire, et le plus petit `int` divisé par `-1`. Le cas de `--release` sera décidé après la v0.
- **Logique** : `and`, `or` et `not` n’acceptent que des `bool` et donnent un `bool`. `and` et `or` n’évaluent la partie droite que si nécessaire.
- **Reste `%`** : il a le signe du diviseur, comme en Lua. `-7 % 2` donne `1`, `7 % -2` donne `-1`. On a toujours `a == a // b * b + a % b`, sauf si `a // b` dépasse : le plus petit `int` `% -1` donne `0`, sans erreur.
- **Commentaires** : `--` jusqu’à la fin de la ligne. Il n’y a pas de commentaire sur plusieurs lignes.
- **Noms** : lettres ASCII, chiffres et `_`, sans commencer par un chiffre.
- **Entiers écrits dans le code** : en décimal, de `0` à `9223372036854775807`. Le signe moins est un opérateur à part.
- **Mots-clés** : `and do else elseif end false function if local not or return then true while`.
- **Erreurs à l’exécution** : même format que celles du compilateur, avec fichier, ligne et colonne. Ce que `print` a déjà affiché reste visible.
- **Code de sortie** : `0` si `main` se termine, `1` après une erreur.
- **Ordre d’évaluation** : de gauche à droite, pour les opérations comme pour les arguments.
- **Optimisation** : `--release` en ajoute, depuis la v0.3.
- **Récursion infinie** : le programme s’arrête avec l’erreur E0210, sans ligne ni colonne. Voir la v0.2.1.
- **Messages d’erreur** : en français, au format `fichier:ligne:colonne: erreur CODE : message`. Les colonnes comptent les caractères à partir de 1.

### Détails de la v0.1

- **`for`** : `for i = début, fin do` ou `for i = début, fin, pas do`, avec des `int` seulement. La borne de fin est incluse. Les bornes et le pas sont calculés une seule fois, avant la boucle.
- **Pas** : `1` s’il n’est pas écrit. Un pas de `0` arrête le programme avec l’erreur E0204.
- **Limites** : aucune boucle ne dépasse, même jusqu’au plus grand ou au plus petit `int`.
- **Compteur** : il n’existe que dans la boucle et ne peut pas être modifié.
- **`break`** : quitte la boucle `for` ou `while` la plus proche. Toujours en dernier dans son bloc, et interdit hors d’une boucle.
- **Mots-clés ajoutés** : `for` et `break`.
- **`float`** : 64 bits, écrit `3.14`, `1e9` ou `1.5e-3`. Il faut un chiffre de chaque côté du point : ni `1.` ni `.5`. Un nombre trop grand est une erreur de compilation.
- **Opérations** : `+ - * /`, le moins unaire et les comparaisons acceptent deux `int` ou deux `float`, jamais un mélange. `//` et `%` restent réservés aux `int`.
- **`/`** : donne toujours un `float`, même avec deux `int` : `6 / 2` donne `3.0`. Diviser par zéro donne `inf`, `-inf` ou `nan`, sans erreur, comme en Lua.
- **Conversions** : `float(n)` prend un `int`. `int(x)` prend un `float` et coupe vers zéro : `int(-3.9)` donne `-3`. S’il ne tient pas dans un `int`, le programme s’arrête avec l’erreur E0205.
- **NaN** : toute comparaison avec NaN est fausse, sauf `~=`. `not (a < b)` n’équivaut donc pas à `a >= b` pour des `float`.
- **`print`** : un seul argument, `int`, `float`, `bool` ou `string`. Un `float` est affiché avec assez de chiffres pour être relu sans perte, et toujours avec un point ou un exposant : `3.0`, `1e+20`.
- **`string`** : texte UTF-8 non modifiable, entre guillemets doubles, sur une seule ligne. Échappements : `\n`, `\t`, `\"` et `\\`. L’octet nul est interdit.
- **Opérations sur les textes** : `..` colle deux `string`, `#s` donne le nombre d’octets (et non de lettres : `#"é"` vaut `2`), `==` et `~=` comparent le contenu. `<` et les autres comparaisons sont refusées.
- **`string(x)`** : convertit un `int`, un `float` ou un `bool`, avec le même texte que `print`.
- **Priorité de `..`** : entre les comparaisons et `+ -`, comme en Lua. **Priorité de `#`** : celle de `not`.
- **Mémoire** : un `string` créé à l’exécution est libéré dès que plus rien ne le désigne. Ceux écrits dans le code ne sont jamais comptés.
- **Noms réservés** : `print`, `int`, `float` et `string` ne peuvent nommer ni fonction ni variable.

### Détails de la v0.2

- **Déclarer un type** : `type Point = { x: int, y: int }`, seulement au niveau du fichier, avant ou après son utilisation. Un type contient au moins un champ, et peut se contenir lui-même. Une virgule finale est permise.
- **Créer une struct** : `{ x = 1, y = 2 }`. Le type vient de l’endroit où va la table : variable avec un type écrit, champ, argument ou valeur renvoyée. `local p = { x = 1, y = 2 }` est donc une erreur. Tous les champs sont obligatoires, dans n’importe quel ordre, sauf ceux de type `T?` qui valent alors `nil`.
- **Champs** : `p.x` lit, `p.x = 3` écrit. Le nom d’un champ peut être celui d’une fonction ou d’un type.
- **Référence** : `local q = p` désigne la même table. `==` et `~=` disent si c’est la même table, pas si le contenu est égal.
- **`print`** : refuse une table et un `T?`.
- **Tableaux** : `{int}` est un tableau d’`int`. `{ 1, 2, 3 }` se comprend seul d’après sa première valeur, `{}` demande un type : `local t: {int} = {}`. `#t` donne sa longueur.
- **Indices** : de `1` à `#t`. Lire ailleurs arrête le programme avec l’erreur E0207.
- **Ajouter et retirer** : `t[#t + 1] = v` ajoute une case à la fin. `t[#t] = nil` retire la dernière. Un tableau n’a donc jamais de trou : écrire plus loin donne E0207, retirer une autre case donne E0208.
- **Pas de `{T?}`** : un tableau ne contient jamais `nil`.
- **Méthodes** : `function Joueur.soigner(self: Joueur, soin: int)` ajoute une méthode à un type : struct, tableau ou type de base. Le premier paramètre est toujours `self`, du type écrit avant le point.
- **Appeler une méthode** : `bob:soigner(20)`, et seulement ainsi. `Joueur.soigner(bob, 20)` n’existe pas. Un nombre, un texte ou une table écrits directement demandent des parenthèses : `({ 1, 2 }):somme()`.
- **Noms de méthodes** : deux types peuvent avoir chacun leur `somme`. Une méthode ne peut pas porter le nom d’un champ de sa struct.
- **`extern`** : `extern "m" function sqrt(x: float): float`, au niveau du fichier. Le nom entre guillemets est celui donné au linker : `"m"` pour `libm`. Pour une bibliothèque hors des dossiers du système, il faut la variable d’environnement `LIBRARY_PATH`.
- **Types possibles avec `extern`** : `c_int`, `c_string`, `int` (64 bits), `float` (`double`) et `bool`. `c_int` et `c_string` ne s’utilisent nulle part ailleurs.
- **Conversions avec le C** : on donne un `int` pour un `c_int`, et le programme s’arrête avec l’erreur E0209 s’il ne tient pas dans 32 bits. On donne un `string` pour un `c_string`. Un `c_string` renvoyé devient un `string?`, car le C peut renvoyer `NULL`. Il est copié, et l’original n’est jamais libéré.
- **Noms interdits avec `extern`** : `main`, et ceux qui commencent par `azur_`.
- **Pas encore possible avec `extern`** : les fonctions à nombre d’arguments variable comme `printf`, les pointeurs et les structs du C.
- **Mots-clés ajoutés** : `type`, `nil` et `extern`.
- **`T?`** : un `T` ou `nil` se range directement dans un `T?`. L’inverse demande un test. `T??` est refusé, et `local x = nil` aussi, car le type est inconnu.
- **Tester `nil`** : `==` et `~=` comparent un `T?` seulement à `nil`. Le compilateur suit ensuite la variable : dans `if x ~= nil then`, après `if x == nil then return end`, à droite de `x ~= nil and`, après `while x == nil do … end`, ou après `x = 5`. Remettre une valeur `T?` dans `x` annule ce qu’on savait. Une boucle qui modifie `x`, même avec un `T`, l’oublie aussi dès son début : utilise alors une variable de type `T`.
- **Champ `T?`** : le test ne compte que pour une variable. Il faut donc écrire `local cible = p.cible`, puis tester `cible`.

### Détails de la v0.2.1

- **`local` en haut d’un fichier** : visible dans tout le fichier, même avant sa ligne. Les valeurs sont calculées dans l’ordre, avant `main` : l’une ne peut donc pas utiliser un `local` de fichier placé plus bas. Leur calcul ne peut pas appeler une fonction du même fichier, qui pourrait lire un `local` encore sans valeur.
- **`T?` en haut d’un fichier** : tester `nil` ne compte pas, comme pour un champ. Il faut d’abord copier la valeur dans une variable.
- **Arguments facultatifs** : les derniers paramètres de type `T?` peuvent manquer dans un appel, et valent alors `nil`.
- **`s:sub(i, j)`** : octets `i` à `j`, comme en Lua. `j` vaut `-1` s’il manque. Un nombre négatif compte depuis la fin.
- **`s:find(texte, début)`** : position en octets de `texte`, ou `nil`. Renvoie un `int?`. `début` vaut `1` s’il manque. Les motifs de Lua n’existent pas : `"."` cherche un point.
- **`s:split(séparateur)`** : renvoie un `{string}`. `(","):split(",")` donne deux textes vides. Un séparateur vide coupe entre tous les octets.
- **`textes:join(séparateur)`** : l’inverse de `split`, sur un `{string}`.
- **`s:byte(i)`** : valeur de l’octet, de `0` à `255`, ou `nil`.
- **`s:to_int()` et `s:to_float()`** : renvoient `int?` et `float?`, ou `nil` si le texte n’est pas un nombre qui tient dans ce type. Les espaces autour sont permis. `"3.0"` n’est pas un `int`.
- **`read_line()`** : ligne suivante de l’entrée, sans son retour à la ligne, ou `nil` à la fin.
- **`program_args()`** : `{string}` qui contient les arguments, sans le nom du programme. `azur run main.azr a b` les transmet.
- **Récursion infinie** : le programme s’arrête avec l’erreur E0210. Tous les `print` déjà faits sont affichés. Une fonction qui finit par `return f(n)` compte comme une autre : elle ne devient jamais une boucle, et peut donc remplir la pile. Avec `ulimit -s unlimited`, cette erreur n’existe pas.
- **Noms réservés ajoutés** : `read_line` et `program_args`. Les méthodes ci-dessus ne peuvent pas être redéfinies sur le même type, mais leurs noms restent libres ailleurs.

### Détails de la v0.3

- **`error(message)`** : prend un `string`. Compte comme une sortie de la fonction, au même titre qu’un `return`.
- **Erreur non rattrapée** : le programme s’arrête avec le code E0211, le message et la position de `error`.
- **`pcall`** : `local ok, résultat, message = pcall(f, a, b)`, et seulement sous cette forme. `f` est le nom d’une fonction écrite en Azur. Les derniers noms peuvent manquer, et `pcall(f, a)` seul est permis.
- **Fonction sans résultat** : `local ok, message = pcall(f, a)`.
- **`ok` et `nil`** : quand `ok` est vrai, `résultat` n’est plus un `T?` mais un `T`. Quand il est faux, `message` est un `string`. Cela cesse si l’une de ces variables est modifiée.
- **Ce que `pcall` rattrape** : `error`, un contrat non respecté, et les erreurs E0201, E0202, E0204, E0205, E0207, E0208 et E0209. Le message ne contient ni code ni position.
- **Ce qu’il ne rattrape pas** : une récursion infinie, la mémoire épuisée, une sortie impossible à écrire, et une erreur dans le calcul des arguments, qui a lieu avant l’appel.
- **Mémoire** : une erreur rend tous les objets des fonctions qu’elle traverse. Les tables déjà modifiées le restent.
- **Contrats** : autant de `requires` et de `ensures` que voulu, juste après la signature. Chaque condition est un `bool`, et ne voit que les paramètres et les `local` de fichier.
- **`ensures`** : voit aussi `result`, si la fonction renvoie quelque chose. Un paramètre modifié y a sa dernière valeur. Un paramètre ne peut pas s’appeler `result` dans une fonction qui a un `ensures`.
- **Contrat non respecté** : erreur E0212, à la position de la condition, avec son texte : `contrat non respecté : requires montant > 0`.
- **Contrats et `nil`** : `requires x ~= nil` ne transforme pas `x` en `T`, car `--release` retire ce contrôle.
- **`--release`** : seulement avec `azur build`, en dernier. Retire les contrats et optimise davantage. Tous les autres contrôles restent, dont le dépassement. Une condition ne doit donc rien modifier.
- **Import** : `import "dossier/joueur" as joueur`. Le chemin part du dossier du fichier qui l’écrit, sans `.azr`. Le même fichier importé à plusieurs endroits n’est chargé qu’une fois.
- **Utiliser un module** : `joueur.creer("Bob")`, `joueur.Joueur` pour un type, et `pcall(joueur.creer, "Bob")`. Aucune variable, aucune fonction ne peut porter le nom d’un module importé dans ce fichier.
- **`export`** : devant `function`, `type` et `extern`. Un `local` de fichier reste privé : une fonction exportée peut le lire ou le modifier.
- **Méthodes exportées** : une méthode écrite dans le même fichier que son type marche partout où ce type arrive. Une méthode ajoutée à un autre type, comme `string` ou `{Joueur}`, demande d’importer son fichier. Deux modules importés ne peuvent pas ajouter la même.
- **Type privé** : une fonction exportée peut recevoir ou renvoyer un type non exporté. L’autre fichier se sert alors de ses valeurs, mais ne peut pas écrire son nom.
- **Types de même nom** : deux fichiers peuvent chacun avoir un type `Point`. Ce sont deux types différents, même avec les mêmes champs.
- **Ordre** : les `local` d’un module importé sont calculés avant ceux du fichier qui l’importe.
- **`main`** : seule celle du fichier donné à `azur` est lancée. `azur check` accepte un fichier sans `main` s’il a un `export`.
- **Mots-clés ajoutés** : `pcall`, `requires`, `ensures`, `import`, `export` et `as`. **Nom réservé ajouté** : `error`.

### Détails de la v0.4

- **Dictionnaires** : `{[string]: int}`. Une clé est un `string` ou un `int`. Une valeur ne peut pas être un `T?`.
- **Créer** : `local d: {[string]: int} = {}` ou `{ bob = 3, ["Léa B"] = 5 }`. Comme en Lua, `bob = 3` a pour clé le texte `"bob"`. Le type doit être écrit, ou venir de l’endroit où va la table.
- **Lire** : `d[k]` est un `T?`, `nil` si la clé est absente. Pour s’en servir, copie-le dans une variable et teste-la.
- **Modifier** : `d[k] = v` ajoute ou remplace. `d[k] = nil` retire, et ne fait rien si la clé est absente.
- **`#d`** : nombre de clés. En Lua, `#` ne sait pas le faire.
- **Parcourir** : `for clé, valeur in pairs(d) do`, dans l’ordre d’ajout, et `for i, valeur in ipairs(t) do` pour un tableau. La deuxième variable est facultative. `ipairs` relit la longueur à chaque tour : ajouter une case à chaque tour ne finit jamais. Retirer une clé puis la remettre pendant `pairs` est un ajout, donc une erreur. `pairs` et `ipairs` n’existent que dans un `for`.
- **Modifier pendant `pairs`** : remplacer une valeur et retirer une clé sont permis. Ajouter une clé provoque l’erreur E0213.
- **`weak`** : devant un champ de type `T?`, où `T` est une struct : `weak parent: Noeud?`. Le champ ne garde pas la struct en vie, et vaut `nil` dès qu’elle est libérée. Il se lit et se modifie comme un autre champ.
- **Limite de `weak`** : ni variable, ni case de tableau, ni valeur de dictionnaire. Une table rangée seulement dans un champ `weak` est libérée aussitôt. Une table `any` qui se contient elle-même n’est donc jamais libérée.
- **`any`** : contient un `int`, un `float`, un `bool`, un `string`, `nil`, ou une table écrite là où un `any` est attendu : `local j: any = { nom = "Bob", tags = { "a", "b" } }`. Ni struct, ni tableau, ni dictionnaire typé. `any?` est refusé, car un `any` peut déjà valoir `nil`.
- **Sortir une valeur d’un `any`** : il suffit de la mettre là où un type est attendu, comme `local n: int = x`, un argument ou `if x then`. Le contrôle a lieu à l’exécution : un autre type provoque l’erreur E0214. Pour un `T?`, `nil` est accepté. `int` et `float` restent différents.
- **Opérateurs** : l’autre côté donne le type, donc `x + 1` attend un `int`. Entre deux `any`, `+ - * /` et les comparaisons d’ordre sont refusés à la compilation. `==` compare un `any` à tout ce qu’il peut contenir, et `1 == 1.0` est vrai comme en Lua.
- **`type(x)`** : donne `"int"`, `"float"`, `"bool"`, `"string"`, `"table"` ou `"nil"`.
- **Table `any`** : ses clés sont des `string` ou des `int`, mélangés. `x.nom` et `x["nom"]` sont la même chose, `nil` si la clé est absente. Donner `nil` à une clé la retire. `#x` compte les clés. `pairs(x)` donne tout, `ipairs(x)` va de 1 à la première clé absente.
- **`print` et `string`** : acceptent un `any`. Une table donne le texte `table`.
- **`{any}` et `{[string]: any}`** : permis. Dans un dictionnaire, une valeur `nil` retire la clé.
- **`azur fmt`** : remplace le fichier. Il corrige le retrait (2 espaces par bloc), les espaces entre les mots, et garde au plus une ligne vide de suite. Il garde les commentaires et les retours à la ligne de l’auteur : il ne coupe ni ne joint aucune ligne. Les fins de ligne Windows deviennent celles de Linux. Un fichier mal écrit n’est pas modifié. Les imports ne sont pas lus.
- **Mots-clés ajoutés** : `in` et `weak`.

### Test comparatif à la v0.2

Cinq petits programmes sont écrits en Azur, Python, JavaScript et Rust. Trois mesures décident de la suite : la vitesse, la longueur du code et le nombre d’essais de l’IA avant un programme correct. Si Azur ne gagne sur aucune, le projet s’arrête ou change d’objectif.

### Démo de la v1 : un bot Discord

Le même bot est écrit en Azur, JavaScript et Python, avec les mêmes commandes. La démo compare la RAM au repos, la RAM sous charge, le temps de calcul par commande et la taille à déployer.

Le temps de réponse vu par l’utilisateur sera proche dans les trois langages, car le réseau domine. L’avantage attendu d’Azur est la RAM et le déploiement en un seul binaire.

La connexion à Discord passe par une bibliothèque C : libcurl ou Concord. Un premier bot limité à `/ping` sert d’essai dès la v0.4.

## Règles d’évolution

- Avant la v1, tout peut changer, même si du code existant casse.
- Après la v1, un changement qui casse du code demande une nouvelle version majeure. `azur fmt` convertit l’ancien code quand c’est possible.
- Chaque changement met à jour ensemble le compilateur, un test et le guide pour les IA.
- Un ajout s’écrit en Azur si possible, sinon dans le runtime, et en dernier recours dans la syntaxe.

## Questions ouvertes

La spécification suppose une réponse à chacun de ces points. Ils restent à confirmer.

- [x] Mémoire : comptage de références avec `weak`, dans la v0.4.
- [x] Dépassement d’un `int` : arrêt avec une erreur.
- [ ] Dépassement d’un `int` en `--release`. Proposition : `--release` garde ces vérifications, et une option séparée `--unchecked` les retire. Voir les mesures dans `docs/benchmarks.md`.
- [ ] Entiers sur Roblox : un nombre Luau n’est exact que jusqu’à 2^53. Limiter `int` à cette plage dans le transpileur ?
- [ ] Conversions entre `int` et `float` : toujours explicites ?
- [ ] Méthodes : `function Joueur.soigner(self: Joueur, …)` comme seule écriture ?
- [x] Modules : `export` et `import … as …`, dans la v0.3.
- [x] Messages du compilateur : en français.
