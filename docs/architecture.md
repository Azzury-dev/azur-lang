# Architecture du compilateur

État : v0.4 complète.

## Outils utilisés

Versions vérifiées le 24 décembre 2026 : LLVM 23.1.7, GCC 16.2.1, glibc
2.44+r95, Valgrind 3.25.1. L'API de LLVM change entre
versions majeures : si `codegen.c` ne compile plus après une mise à jour, compare
d'abord avec `llvm-config --version`.

Les programmes sont assemblés par `cc` (GCC), qui doit donc être installé.

## Le trajet d'un programme

```
fichier.azr → main.c → modules.c → lexer.c → parser.c → checker.c → codegen.c → linker → exécutable
```

1. **modules.c**, appelé par main.c, lit `prelude.azr`, le fichier du programme et tous
   ceux qu'il importe. Leur texte reste chargé jusqu'à la fin, car les jetons pointent
   dedans au lieu de le copier.
2. **lexer.c** découpe le texte. Chaque appel à `lexer_next` renvoie un `Token` :
   son genre, son texte, sa ligne, sa colonne et sa valeur si c'est un nombre.
   Les espaces et les commentaires disparaissent ici.
3. **parser.c** demande les jetons un par un et construit l'arbre décrit dans
   `ast.h` : un `Program` contient des `Module` (un par fichier). Un `Module` contient des
   `Structure` (types déclarés), des `Function` et ses `local`. Une `Function` contient
   des `Statement` (instructions), qui contiennent des `Expression`.
   Un module vient toujours après ceux qu'il importe : le prélude est le premier, le
   fichier du programme le dernier. Le vérificateur et le générateur suivent cet ordre.

4. **checker.c** vérifie les noms et les types, et complète l'arbre : chaque
   `Expression` reçoit son `type`, et chaque utilisation d'une variable pointe
   vers sa déclaration (`Variable`). Ces champs sont marqués `[checker]` dans
   `ast.h`. Le générateur n'a donc aucun nom de variable à chercher.

5. **codegen.c** traduit l'arbre en code LLVM, le fait vérifier par LLVM
   (`LLVMVerifyModule`), l'optimise et écrit un fichier objet `.o`.

6. **main.c** lance `cc`, qui assemble ce `.o` et `runtime.o` en exécutable.
   `runtime.o` vient de `runtime/runtime.c`. Lui et `prelude.azr` doivent rester à côté
   de `azur`.

Les commandes sont dans la table `commands` de `main.c`.

## Lire l'arbre

`build/azur --tree fichier.azr` montre comment ton code est compris. Chaque
opération est entre parenthèses : `1 + 2 * 3` s'affiche `(1 + (2 * 3))`. Un
`elseif` s'affiche comme un `if` dans un `else`, car c'est ainsi qu'il est rangé.

## Le parser

- Une fonction par règle de grammaire, avec la règle en commentaire.
- Les priorités sont toutes dans `binary_precedence`.
- À la première erreur de syntaxe, le jeton courant devient la fin du fichier :
  toutes les fonctions en cours se terminent seules. Une seule erreur de syntaxe
  est donc signalée par compilation.
- L'arbre a au plus `AST_MAX_DEPTH` niveaux (`ast.h`). Au-delà, l'erreur E0019
  évite que les fonctions récursives épuisent la pile. `enter_level` compte les
  parenthèses et les blocs, `update_height` les longues chaînes `1 + 1 + ...`.

## Le vérificateur

- Un type écrit dans le source est d'abord un simple nom (`TYPE_NAMED`).
  `resolve_type` le remplace par ce qu'il désigne. Compare toujours deux types avec
  `same_type`, jamais avec `==`.
- Une table `{ ... }` ne dit pas son type : `check_value_as` lui donne celui de
  l'endroit où elle va (variable, champ, argument ou valeur renvoyée).
- Une méthode est une `Function` dont `receiver` n'est pas `NULL`. Dans un appel
  `bob:soigner(20)`, `bob` est simplement le premier argument : le générateur traite
  donc les méthodes comme les autres fonctions.
- Une fonction `extern` est une `Function` sans corps, avec `library`. Vue d'Azur, elle
  prend des `int` et des `string` (`argument_type`). Le générateur convertit dans
  `call_extern`, et `main.c` ajoute `-lNOM` au linker.
- `expect_type` accepte un `T` ou `nil` à la place d'un `T?`, et note la conversion dans
  `converted`. Le générateur la fait dans `convert_to_optional`.
- Le suivi de `nil` tient dans `is_not_nil`, un bool par variable. `learn_from` lit une
  condition, `save_not_nil` et `merge_not_nil` gèrent les branches d'un `if`,
  `forget_assigned` prépare les boucles.
- Un `local` de fichier est une `Variable` avec `is_global`. Toute fonction appelée peut le
  modifier : le générateur le traite donc comme un champ, et le suivi de `nil` l'ignore.
- Un appel où il manque des arguments `T?` est complété par des `nil` (`check_arguments`).
- Deux passages : les signatures de toutes les fonctions, puis leurs corps. Une
  fonction peut donc être appelée avant sa définition. Les erreurs de signature
  sortent en premier.
- `print`, `int`, `float`, `string`, `error` et `type` sont dans `builtin_names`, et leurs règles dans
  `check_builtin_call`. Le générateur les traduit dans `generate_builtin_call`.
- Ce qui est fautif reçoit `TYPE_UNKNOWN`, que toutes les règles acceptent en
  silence. C'est ce qui évite les erreurs en cascade : une nouvelle règle doit
  passer par `expect_type`, ou ignorer `TYPE_UNKNOWN` elle-même.
- Les variables visibles forment une liste, la plus récente en premier. La
  première trouvée est donc la bonne, et `leave_block` retire celles du bloc.

## Le générateur

`build/azur --llvm fichier.azr` montre le code LLVM avant optimisation. Essaie-le
sur un petit programme en lisant `codegen.c`.

- Chaque variable a une case en mémoire (`alloca`), réservée au début de la
  fonction. L'optimiseur en fait ensuite des registres.
- `if`, `while`, `and`, `or` créent des blocs. `continue_in` choisit le bloc où
  va la suite du code. Après un `return`, un bloc est fini : `block_is_finished`.
- Un `for` compte ses tours à l'avance (`generate_for_bounds`). Tester `i <= fin`
  à chaque tour ferait déborder `i` quand la fin est le plus grand `int`.
- `fail_if` ajoute un contrôle : si la condition est vraie, le programme appelle
  une fonction de `runtime.c` qui signale l'erreur, puis quitte la fonction.
- `generate_binary` choisit entre `generate_float_operation` et
  `generate_int_operation` selon le type du côté gauche.
- Une fonction Azur `f` s'appelle `azur_fn_f` dans l'exécutable, et celles du
  runtime `azur_rt_...`. Aucun nom ne peut donc gêner ceux du C.
  Seule une fonction `extern` garde son vrai nom : `main` et `azur_...` lui sont
  interdits.
- Une « erreur interne du compilateur » (E0904) est une faute de `codegen.c`, pas
  du programme Azur.

## Les dictionnaires

`Dictionary` (`runtime.c`) garde ses clés et valeurs dans `entries`, par ordre d'ajout. `slots`
dit où trouver une clé dans `entries`. Retirer une clé marque seulement sa case. Quand
`entries` est plein, `grow_dictionary` recopie les cases encore utiles.

`codegen.c` reçoit l'adresse d'une valeur, puis la lit ou l'écrit lui-même : `runtime.c` n'a
pas besoin de connaître son type. `for ... in` range la table dans une variable cachée,
`statement->collection`, qui la garde en vie pendant la boucle.

## Les champs weak

Une struct que vise un champ `weak` (`has_weak_users`) a un champ caché après l'en-tête. Il
contient un objet `Weak` (`runtime.c`), créé à la première utilisation. Le champ `weak`
contient l'adresse de cet objet et non celle de la struct : `field_content` la prépare,
`azur_rt_weak_target` retrouve la struct. Quand celle-ci meurt, sa fonction `destroy` appelle
`azur_rt_forget_target`, et tous ses champs `weak` valent `nil`.

## Les any

- Un `any` est l'adresse d'un objet `Any` (`runtime.c`), qui contient le genre de la valeur et
  la valeur. `nil` est l'adresse nulle.
- `expect_type` (`checker.c`) accepte un `any` à la place d'un type simple, ou l'inverse, et
  note la conversion dans `Expression.converted`. `ast_value_type` donne le type après elle :
  **le générateur doit l'utiliser** au lieu de `expression->type` pour un opérande.
- `convert_to_any` et `convert_from_any` (`codegen.c`) font la conversion.
- Une table `any` est un `Dictionary` de type `type_any_table`. `x.nom` suit donc le même
  chemin que `d["nom"]` : `generate_lookup`.

## azur fmt

- `format.c` ne suit pas le trajet habituel : `modules_load_alone` lit un seul fichier et le
  parser vérifie qu'il est bien écrit, puis `format_source` repart des jetons.
- `token_indent` choisit le retrait d'une ligne, `needs_space` l'espace entre deux jetons.
  Aucune des deux ne regarde les espaces de départ : relancer `azur fmt` ne change donc rien.
- Un nouveau mot-clé qui ouvre un bloc s'ajoute dans `is_opener`, et un nouvel opérateur entre
  `TOKEN_PLUS` et `TOKEN_ASSIGN` n'a besoin de rien.
- `replace_file` (`main.c`) écrit un fichier voisin, puis le renomme.

## Les modules

- `load_import` (`modules.c`) charge un fichier juste avant celui qui l'importe.
  `is_loading` est vrai tant que ses propres imports ne sont pas chargés : retomber sur
  un tel fichier est un cycle.
- Le parser reconnaît `joueur.creer()` et `joueur.Joueur` car il connaît déjà les imports
  du fichier. L'appel garde le nom du module dans `Expression.module`, le type dans
  `Type.module`.
- `is_visible` (`checker.c`) décide si un nom écrit sans module peut désigner une fonction.
  `find_imported_function` et `find_imported_structure` cherchent ceux écrits avec.
- Deux fonctions de même nom dans deux fichiers ne se gênent pas : LLVM renomme la seconde.

## La mémoire

Une struct, un tableau ou un `string` créé à l'exécution est un objet compté : `Object` dans `runtime.c`. Son
compteur donne le nombre d'endroits qui le possèdent. Le code du générateur suit
trois règles :

1. Lire une variable de la fonction **prête** son objet, sans toucher au compteur.
2. Toute autre expression donne un objet **possédé** : il faut le ranger ou le
   libérer. `generate_operand` et `release_operand` font ce choix pour toi. Un champ
   ou un `local` de fichier est aussi prêté, mais seulement si aucun appel ne peut le modifier avant son
   utilisation (`contains_call`).
3. Pour ranger ou renvoyer une valeur, utilise `generate_owned`, qui possède
   toujours le résultat.

`release_variables` libère les variables d'un bloc. Un `return` libère toutes celles
de la fonction, un `break` celles de la boucle. Les arguments sont prêtés pendant
l'appel, donc un paramètre n'est pas libéré, sauf s'il est modifié dans la fonction.

Les textes écrits dans le code ont un compteur négatif, et ne sont jamais libérés.

`generate_counting` écrit lui-même `.retain` et `.release` en LLVM, pour la vitesse. Quand un
compteur arrive à zéro, `.release` appelle `azur_rt_destroy`, dans `runtime.c`.

Une struct commence en mémoire comme `Object`, puis viennent ses champs
(`struct_layout`). Si elle contient des objets, `create_destroy` produit la fonction
qui les rend. Les objets morts attendent dans une liste (`azur_rt_drop`) au lieu de se
libérer l'un dans l'autre : une longue liste chaînée ne vide donc pas la pile.

Un tableau est un `Array` dans `runtime.c` : longueur, capacité et adresse des valeurs.
Le code produit lit ces champs directement (`array_layout`), pour que `t[i]` soit
rapide. Si tu changes `Array`, change aussi `declare_array_functions`.

Un `T?` compté est la même adresse, nulle pour `nil`. Pour `int?`, `float?` et `bool?`,
c'est une paire : un bool qui dit si la valeur existe, puis la valeur.

**Limite connue** : deux tables qui se désignent l'une l'autre ne sont jamais libérées,
sauf si un champ `weak` coupe le cycle. Un `any` n'a pas de `weak`.

## Les erreurs à l'exécution et pcall

Une erreur appelle une fonction `azur_rt_...` de `runtime.c`, qui finit dans `raise_error`.
Sans `pcall` en cours, le programme s'arrête là. Sinon :

1. `raise_error` garde le message, met `azur_rt_has_failed` à vrai et revient.
2. Le code produit saute au bloc donné par `failure_block`. Ce bloc rend un objet, puis saute
   à celui qui rend le précédent, et ainsi de suite : objets du calcul en cours, puis
   variables. Le dernier fait un `return` sans vraie valeur.
3. L'appelante lit `azur_rt_has_failed` juste après l'appel (`leave_if_failed`) et fait de
   même, jusqu'à la fonction qui contient le `pcall`.
4. `azur_rt_end_pcall` remet la variable à faux et donne le message.

Les objets du calcul en cours sont dans la liste `held` du générateur. `generate_operand` et
`release_operand` la tiennent à jour. **Si tu gardes un objet possédé pendant que du code qui
peut échouer s'exécute, entoure-le de `hold` et `let_go`**, sinon une erreur le perdra. Ajoute
alors le cas à `tests/programs/pcall.azr`.

Sans aucun `pcall` dans le programme, `leave_if_failed` ne produit rien.

`generate_contracts` traduit un contrat comme un `if` qui signale l'erreur E0212 : les
`requires` au début de la fonction, les `ensures` avant chaque retour.

## Le runtime

`runtime.c` contient `print`, les erreurs à l'exécution et le vrai `main`, qui
appelle `azur_start`. Produite par `generate_start`, celle-ci calcule les `local` de
fichier puis lance le `main` du programme.

`prelude.azr` contient les fonctions fournies par Azur, écrites en Azur. Le vérificateur
les montre à tous les fichiers, et seules celles qui servent sont traduites.

## Comment ajouter une fonction fournie

1. `runtime/prelude.azr` : écris-la en Azur. Une méthode s'ajoute comme dans un programme.
2. Si elle a besoin du C, écris une fonction `azur_rt_...` dans `runtime.c`, et déclare-la
   avec `extern "azur"` en haut du prélude. Rien ne vérifie que les paramètres
   correspondent. Un texte ou un tableau renvoyé par le C doit être neuf : Azur le possède.
3. `tests/programs/` et `docs/spec.md` : un programme et la règle.

`print`, `int`, `float` et `string` acceptent plusieurs types : elles sont donc dans le
compilateur. Le générateur appelle aussi directement des fonctions de `runtime.c`,
déclarées dans `declare_runtime` (`codegen.c`).

## Les fichiers temporaires

Le `.o` va dans un dossier temporaire, supprimé même en cas d'échec. Pendant ce
temps, Ctrl-C est retardé pour que la suppression ait toujours lieu. `azur run`
supprime l'exécutable juste avant de le lancer : Linux le permet si le fichier
est déjà ouvert.

## Les limites connues

Le message d'une récursion infinie (E0210) ne donne pas la ligne : `runtime.c` reçoit
seulement un signal de Linux (`watch_stack`). LLVM ne doit pas changer `return f(n)` en
boucle, sinon la pile ne se remplit jamais : voir `disable-tail-calls` dans
`declare_function`.

## Les erreurs

Tous les messages du compilateur sont dans la table de `diagnostic.c`, chacun avec
un code stable. Ceux des programmes compilés sont en haut de `runtime.c`. Le lexer n'affiche rien : il renvoie un `TOKEN_ERROR` qui contient le
genre d'erreur, et le parser l'affiche. Le lexer peut donc continuer et trouver
plusieurs erreurs d'un coup.

Quand il manque quelque chose, l'erreur montre le jeton trouvé à la place. S'il
est sur une autre ligne, elle montre plutôt la fin de la ligne incomplète. Voir
`error_position` dans `parser.c`.

Chaque message est écrit en mémoire entre `start_report` et `finish_report`. C'est
`finish_report` qui choisit entre texte et JSON, selon le champ `json` de
`Diagnostics`. Cette structure suit toute la compilation et compte les erreurs.

Pour ajouter une erreur : un genre dans `DiagnosticKind` (`diagnostic.h`), puis
son code et son message dans `diagnostic_texts` (`diagnostic.c`). Choisis ensuite
la fonction `diagnostic_report_...` dont la forme convient.

## Les tests

- `make test` : lance tout.
- `make asan` : même chose avec AddressSanitizer, qui trouve les fuites et les
  accès invalides.
- `make valgrind` : cherche les mêmes problèmes avec Valgrind, dans
  `tests/run_valgrind.sh`. Compte moins d'une minute. S'il refuse de démarrer
  (« function redirection »), la glibc n'est plus à jour : `sudo pacman -Syu`.
- `tests/test_lexer.c` : teste le lexer directement.
- `tests/run_programs.sh` : teste le compilateur entier sur cinq dossiers.
  - `tests/errors/NOM.azr` : programme fautif, message attendu dans `NOM.expected`.
  - `tests/trees/NOM.azr` : programme correct, arbre attendu dans `NOM.expected`.
  - `tests/valid/NOM.azr` : programme correct, accepté sans aucun message.
  - `tests/programs/NOM.azr` : programme lancé. `NOM.expected` contient ce qu'il
    affiche, puis `[code N]`, son code de sortie.
  - `tests/json/NOM.azr` : vérifié avec `--json`, même format de `NOM.expected`.
- `tests/run_depth.sh` : fabrique des programmes très profonds et vérifie E0019.
- `tests/run_leaks.sh` : lance `tests/programs/` sous Valgrind. Toute nouvelle
  valeur comptée a besoin d'un programme ici, avec `return` et `break`.
- `tests/run_format.sh` : `azur fmt` sur `tests/format/`, puis sur tous les fichiers du projet.
- `tests/run_guide.sh` : compile et lance les exemples de `docs/guide-ia.md`.
- `tests/run_build.sh` : noms de fichiers difficiles, fichiers temporaires.

## Comment ajouter un mot-clé

1. `lexer.h` : ajoute `TOKEN_...` dans la partie « Mots-clés ».
2. `lexer.c` : ajoute une ligne dans `keywords` et une dans `token_names`.
3. `tests/test_lexer.c` : ajoute-le dans `test_keywords`.
4. `docs/spec.md` : ajoute-le à la liste des mots-clés.
5. `parser.c` : pour une instruction, ajoute un `case` dans `parse_statement`,
   sa fonction `parse_...`, et un genre dans `StatementKind` (`ast.h`). GCC
   signale alors le `switch` à compléter dans `ast.c` pour l'affichage.
6. `tests/trees/statements.azr` et `.expected` : ajoute un exemple.
7. `checker.c` : ajoute un `case` dans `check_statement` et sa fonction
   `check_...`. Vérifie aussi si `always_leaves` est concernée.
8. `tests/valid/` et `tests/errors/` : ajoute un exemple correct et un fautif.
9. `codegen.c` : ajoute un `case` dans `generate_statement` et sa fonction
   `generate_...`, sur le modèle de `generate_while`.
10. `tests/programs/` : ajoute un programme qui l'utilise.

## Comment ajouter un opérateur

1. `lexer.h` : ajoute `TOKEN_...` dans la partie « Opérateurs ».
2. `lexer.c` : ajoute une ligne dans `token_names` et un `case` dans
   `scan_symbol`. Si l'opérateur a deux caractères, suis le modèle de `<=`.
3. `tests/test_lexer.c` : ajoute-le dans `test_symbols`.
4. `docs/spec.md` : ajoute-le à la liste des opérateurs.
5. `parser.c` : pour un opérateur binaire, ajoute un `case` dans
   `binary_precedence`. Rien d'autre : l'arbre garde le jeton de l'opérateur.
   Pour un opérateur unaire, complète la condition de `parse_unary`.
6. `tests/trees/priorities.azr` et `.expected` : ajoute un exemple.
7. `checker.c` : ajoute un `case` dans `binary_result`, à côté des opérateurs qui
   ont les mêmes types. Pour un opérateur unaire, complète `unary_result`.
8. `tests/errors/types_operands.azr` et `.expected` : ajoute un mauvais type.
9. `codegen.c` : ajoute un `case` dans `generate_int_operation`,
   `generate_float_operation` ou `generate_unary`.
   Sans lui, la compilation s'arrête avec E0904.
10. `tests/programs/` : ajoute un programme qui l'utilise, erreurs comprises.

### Exemple terminé : `%`

Voici tout ce qui a été modifié pour `%`. Suis la même liste pour un autre
opérateur, avec `git grep TOKEN_PERCENT` pour retrouver chaque endroit du code.

| Fichier | Modification |
| --- | --- |
| `src/lexer.h` | `TOKEN_PERCENT` dans `TokenKind` |
| `src/lexer.c` | une ligne dans `token_names`, un `case '%'` dans `scan_symbol` |
| `src/parser.c` | un `case` dans `binary_precedence`, avec `*` et `//` |
| `src/checker.c` | un `case` dans `binary_result`, avec les autres calculs sur `int` |
| `src/codegen.c` | un `case` dans `generate_int_operation`, qui appelle `floor_remainder` |
| `tests/test_lexer.c` | le symbole et son jeton dans `test_symbols` |
| `tests/trees/priorities` | `1 + x % 2`, `-x % 2`, `8 % 5 * 2`, `8 * 5 % 2` |
| `tests/errors/types_operands` | `n % b`, avec `b` de type `bool` |
| `tests/programs/remainder` | les signes, les bornes, le lien avec `//` |
| `tests/programs/remainder_by_zero` | l'arrêt avec E0202 |
| `docs/spec.md` | opérateurs, priorités, types et règle du reste |

Rien à changer dans `ast.c`, qui affiche le texte du jeton, ni dans `runtime.c`,
car l'erreur de division par zéro existait déjà.

Le seul vrai travail est dans `floor_remainder` (`codegen.c`). Avant d'écrire une
telle fonction, cherche les cas où l'instruction du processeur ne suit pas la
règle d'Azur. Pour `%`, il y en avait trois, expliqués dans son code :

1. Diviser par zéro : `fail_if_zero`, commun avec `//`.
2. Le plus petit `int` `% -1` : planterait, alors que le résultat est 0.
3. Le signe du reste : -1 pour `-7 % 2`, au lieu de 1.

## Comment ajouter un type

Pour le lexer et le parser, un type est un nom ordinaire : rien à y changer, sauf
si ses valeurs s'écrivent d'une nouvelle façon (comme `3.14`).

1. `types.h` et `types.c` : ajoute `TYPE_...` dans `TypeKind`, et sa constante
   `type_...`.
2. `checker.c` : ajoute son nom dans `basic_types`, puis décide
   quels opérateurs l'acceptent dans `binary_result` et `unary_result`.
3. `docs/spec.md`, `tests/valid/` et `tests/errors/` : la règle et ses exemples.
4. `codegen.c` : ajoute-le dans `llvm_type`, puis ses valeurs dans
   `generate_expression` et ses opérations dans `generate_binary`.
5. `tests/programs/` : ajoute un programme qui l'utilise.
