# Avancement

Pour reprendre : lis `CLAUDE.md`, `docs/spec.md`, `docs/architecture.md`, puis
ce fichier. `git log` donne le détail de ce qui est fini.

## Fait

- v0 (tag `v0`).
- v0.1 (tag `v0.1`) : erreurs en JSON, `for` et `break`, `float`, `string`.
- v0.2 (tag `v0.2`) : structs, `T?`, tableaux, méthodes, `extern`.
- Test comparatif avec Python et JavaScript (`docs/benchmarks.md`).
- Exemples à essayer dans `examples/`.
- v0.2.1 (tag `v0.2.1`) : textes, clavier, `local` de fichier, récursion infinie.
- Test avec des IA neuves, deux tours (`docs/test-ia.md`).
- Vitesse de `strings` et `structs` : au niveau de JavaScript ou mieux.
- v0.3 (tag `v0.3`) : `error`, `pcall`, contrats, `--release`, modules.
- v0.4 (tag `v0.4`) : dictionnaires, `pairs`, `ipairs`, `weak`, `any`, `type(x)`, `azur fmt`.

## En cours

Rien. La suite reste à choisir avec Robin.

## Reste à faire

- Faire valider les choix récents de `docs/decisions.md`.
- Test comparatif avec Rust, qui n'est pas installé.

## Limites connues

- Deux tables qui se désignent l'une l'autre ne sont jamais libérées, sauf si l'un des deux
  champs est `weak`. Une table `any` qui se contient elle-même ne l'est jamais.
- Vider un grand dictionnaire en retirant toujours sa première clé avec `pairs` est lent.
- Un `pcall` dans le programme ralentit les appels de fonctions : 18 % sur `fib(40)`.
- Un `any` ne peut contenir ni struct, ni tableau ou dictionnaire typé.
- `azur fmt` ne coupe pas les lignes trop longues.
- Une récursion infinie donne un message sans ligne ni colonne.
