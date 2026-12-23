# Architecture du compilateur

État : étape 3 sur 4 (build, lexer, parser, vérificateur). Ce document grandit à chaque étape.

## Outils utilisés

Versions vérifiées le 23 décembre 2026 : LLVM 23.1.5, GCC 16.2.1. L'API de LLVM
change entre versions majeures : si `codegen.c` ne compile plus après une mise
à jour, compare d'abord avec `llvm-config --version`.

## Le trajet d'un programme

```
fichier.azr → main.c → lexer.c → parser.c → checker.c → codegen.c → linker → exécutable
              fait     fait      fait       fait        étape 4     étape 4
```

1. **main.c** lit tout le fichier en mémoire. Ce texte reste chargé jusqu'à la
   fin, car les jetons pointent dedans au lieu de le copier.
2. **lexer.c** découpe le texte. Chaque appel à `lexer_next` renvoie un `Token` :
   son genre, son texte, sa ligne, sa colonne et sa valeur si c'est un entier.
   Les espaces et les commentaires disparaissent ici.

3. **parser.c** demande les jetons un par un et construit l'arbre décrit dans
   `ast.h` : un `Program` contient des `Function`, qui contiennent des
   `Statement` (instructions), qui contiennent des `Expression`.

4. **checker.c** vérifie les noms et les types, et complète l'arbre : chaque
   `Expression` reçoit son `type`, et chaque utilisation d'une variable pointe
   vers sa déclaration (`Variable`). Ces champs sont marqués `[checker]` dans
   `ast.h`. Le générateur n'aura donc aucun nom de variable à chercher.

Pour l'instant, `build/azur fichier.azr` vérifie le programme sans rien produire.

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

- Deux passages : les signatures de toutes les fonctions, puis leurs corps. Une
  fonction peut donc être appelée avant sa définition. Les erreurs de signature
  sortent en premier.
- `print` est décrite comme une fonction ordinaire dans `checker_check`.
- Ce qui est fautif reçoit `TYPE_UNKNOWN`, que toutes les règles acceptent en
  silence. C'est ce qui évite les erreurs en cascade : une nouvelle règle doit
  passer par `expect_type`, ou ignorer `TYPE_UNKNOWN` elle-même.
- Les variables visibles forment une liste, la plus récente en premier. La
  première trouvée est donc la bonne, et `leave_block` retire celles du bloc.

## Les erreurs

Tous les messages sont dans la table de `diagnostic.c`, chacun avec un code
stable. Le lexer n'affiche rien : il renvoie un `TOKEN_ERROR` qui contient le
genre d'erreur, et le parser l'affiche. Le lexer peut donc continuer et trouver
plusieurs erreurs d'un coup.

Quand il manque quelque chose, l'erreur montre le jeton trouvé à la place. S'il
est sur une autre ligne, elle montre plutôt la fin de la ligne incomplète. Voir
`error_position` dans `parser.c`.

Pour ajouter une erreur : un genre dans `DiagnosticKind` (`diagnostic.h`), puis
son code et son message dans `diagnostic_texts` (`diagnostic.c`). Choisis ensuite
la fonction `diagnostic_report_...` dont la forme convient.

## Les tests

- `make test` : lance tout.
- `make valgrind` : relance tout en cherchant les fuites et accès invalides.
  Sur Arch, Valgrind télécharge les symboles de la glibc. S'il refuse de démarrer
  (« function redirection »), la glibc n'est plus à jour : `sudo pacman -Syu`.
- `make asan` : cherche les mêmes problèmes avec AddressSanitizer. Il remplace
  Valgrind en attendant : au 23 décembre 2026, Valgrind ne démarre pas ici, car
  la glibc installée (2.44+r78) n'a plus de symboles en ligne.
- `tests/test_lexer.c` : teste le lexer directement.
- `tests/run_programs.sh` : teste le compilateur entier sur trois dossiers.
  - `tests/errors/NOM.azr` : programme fautif, message attendu dans `NOM.expected`.
  - `tests/trees/NOM.azr` : programme correct, arbre attendu dans `NOM.expected`.
  - `tests/valid/NOM.azr` : programme correct, accepté sans aucun message.
- `tests/run_depth.sh` : fabrique des programmes très profonds et vérifie E0019.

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
   `check_...`. Vérifie aussi si `always_returns` est concernée.
8. `tests/valid/` et `tests/errors/` : ajoute un exemple correct et un fautif.
9. Générateur : à compléter à l'étape 4.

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
9. Générateur : à compléter à l'étape 4.

## Comment ajouter un type

Pour le lexer et le parser, un type est un nom ordinaire : rien à y changer, sauf
si ses valeurs s'écrivent d'une nouvelle façon (comme `3.14`).

1. `ast.h` : ajoute `TYPE_...` dans `Type`. GCC signale le `switch` à compléter
   dans `ast_type_name` (`ast.c`).
2. `checker.c` : ajoute son nom dans `known_types` (`resolve_type`), puis décide
   quels opérateurs l'acceptent dans `binary_result` et `unary_result`.
3. `docs/spec.md`, `tests/valid/` et `tests/errors/` : la règle et ses exemples.
4. Générateur : à compléter à l'étape 4.
