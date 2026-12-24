# Avancement

Pour reprendre : lis `CLAUDE.md`, `docs/spec.md`, `docs/architecture.md`, puis
ce fichier. `git log` donne le détail de ce qui est fini.

## Fait

- v0 (tag `v0`).
- v0.1 (tag `v0.1`) : erreurs en JSON, `for` et `break`, `float`, `string`.
- v0.2 (tag `v0.2`) : structs, `T?`, tableaux, méthodes, `extern`.
- Test comparatif avec Python et JavaScript (`docs/benchmarks.md`).
- Exemples à essayer dans `examples/`.

## En cours

v0.2.1 : textes, clavier, `local` de fichier, récursion infinie.

## Reste à faire

- Test comparatif avec Rust, qui n'est pas installé.
- `docs/guide-ia.md` et test avec des IA neuves (8 exercices, deux tours).
- Vitesse de `strings` et `structs` face à JavaScript.
- v0.3 : `error`, `pcall`, contrats, modules.
- v0.4 : dictionnaires, `any`, `weak`, `azur fmt`.

## Limites connues

- Deux tables qui se désignent l'une l'autre ne sont jamais libérées (`weak`, v0.4).
- Une récursion infinie tue le programme sans message d'Azur.
- Aucune façon de lire un caractère ou un morceau de `string`, ni une entrée au clavier.
- Pas de `local` en haut d'un fichier, alors que la spec le prévoit.
