# Architecture du compilateur

État : étape 1 sur 4 (build et lexer). Ce document grandit à chaque étape.

## Outils utilisés

Versions vérifiées le 23 décembre 2026 : LLVM 23.1.5, GCC 16.2.1. L'API de LLVM
change entre versions majeures : si `codegen.c` ne compile plus après une mise
à jour, compare d'abord avec `llvm-config --version`.

## Le trajet d'un programme

```
fichier.azr → main.c → lexer.c → parser.c → checker.c → codegen.c → linker → exécutable
              fait     fait      étape 2    étape 3     étape 4     étape 4
```

1. **main.c** lit tout le fichier en mémoire. Ce texte reste chargé jusqu'à la
   fin, car les jetons pointent dedans au lieu de le copier.
2. **lexer.c** découpe le texte. Chaque appel à `lexer_next` renvoie un `Token` :
   son genre, son texte, sa ligne, sa colonne et sa valeur si c'est un entier.
   Les espaces et les commentaires disparaissent ici.

Pour l'instant, `build/azur fichier.azr` affiche les jetons.

## Les erreurs

Tous les messages sont dans la table de `diagnostic.c`, chacun avec un code
stable. Le lexer n'affiche rien : il renvoie un `TOKEN_ERROR` qui contient le
genre d'erreur, et l'appelant l'affiche. Le lexer peut donc continuer et
trouver plusieurs erreurs d'un coup.

Pour ajouter une erreur : un genre dans `DiagnosticKind` (`diagnostic.h`), puis
son code et son message dans `diagnostic_texts` (`diagnostic.c`).

## Les tests

- `make test` : lance tout.
- `make valgrind` : relance tout en cherchant les fuites et accès invalides.
  Sur Arch, Valgrind télécharge les symboles de la glibc. S'il refuse de démarrer
  (« function redirection »), la glibc n'est plus à jour : `sudo pacman -Syu`.
- `make asan` : cherche les mêmes problèmes avec AddressSanitizer. Il remplace
  Valgrind en attendant : au 23 décembre 2026, Valgrind ne démarre pas ici, car
  la glibc installée (2.44+r78) n'a plus de symboles en ligne.
- `tests/test_lexer.c` : teste le lexer directement.
- `tests/errors/NOM.azr` : programme fautif, message attendu dans `NOM.expected`.

## Comment ajouter un mot-clé

1. `lexer.h` : ajoute `TOKEN_...` dans la partie « Mots-clés ».
2. `lexer.c` : ajoute une ligne dans `keywords` et une dans `token_names`.
3. `tests/test_lexer.c` : ajoute-le dans `test_keywords`.
4. `docs/spec.md` : ajoute-le à la liste des mots-clés.
5. Parser, vérificateur, générateur : à compléter aux étapes suivantes.

## Comment ajouter un opérateur

1. `lexer.h` : ajoute `TOKEN_...` dans la partie « Opérateurs ».
2. `lexer.c` : ajoute une ligne dans `token_names` et un `case` dans
   `scan_symbol`. Si l'opérateur a deux caractères, suis le modèle de `<=`.
3. `tests/test_lexer.c` : ajoute-le dans `test_symbols`.
4. `docs/spec.md` : ajoute-le à la liste des opérateurs.
5. Parser, vérificateur, générateur : à compléter aux étapes suivantes.

## Comment ajouter un type

Rien à faire dans le lexer : `int` et `bool` sont des noms ordinaires, auxquels
le vérificateur donnera un sens. La suite sera décrite à l'étape 3.
