# Mesures de vitesse

## fib(40) récursif

Mesuré par Robin sur sa machine, noté le 24 décembre 2026, avec la v0 d'Azur.

| Programme | Temps | Par rapport à Azur |
| --- | --- | --- |
| C, `clang -O2` | 0,33 s | 1,7 fois plus rapide |
| C, `clang -O2 -ftrapv` | 0,56 s | identique |
| **Azur** | **0,56 s** | |
| Node | 0,90 s | 1,6 fois plus lent |
| Python | 9,59 s | 17 fois plus lent |

`-ftrapv` demande à clang d'arrêter le programme quand un entier signé dépasse,
comme le fait Azur.

**Conclusion** : l'écart avec le C vient de la vérification des dépassements. Avec
la même vérification, le C met le même temps qu'Azur.

Cette mesure ne porte que sur des appels de fonction, des additions, des
soustractions et des comparaisons d'`int`.

## Test comparatif, v0.2 puis v0.2.1

Cinq programmes de `benchmarks/`, écrits de la même façon dans chaque langage et qui
affichent exactement les mêmes résultats. Mesuré le 24 décembre 2026 sur un AMD Ryzen 7
7735HS, avec Python 3.14.10 et Node 26.15.1. Rust n'est pas installé, donc pas mesuré.

Temps : le meilleur de 5 lancements, démarrage compris mais pas la compilation d'Azur.
Mémoire : le maximum atteint. Lignes : sans les lignes vides ni les commentaires.

| Programme | Langage | Temps | Mémoire | Lignes |
| --- | --- | --- | --- | --- |
| calcul | Azur | 0.32 s | 1.7 Mo | 48 |
| calcul | Python | 8.24 s | 11.9 Mo | 35 |
| calcul | JavaScript | 1.55 s | 60.5 Mo | 46 |
| strings | Azur | 0.55 s, puis **0.22 s** | 2.2 Mo | 26 |
| strings | Python | 0.98 s | 12.1 Mo | 21 |
| strings | JavaScript | 0.37 s | 91.3 Mo | 24 |
| structs | Azur | 0.13 s, puis **0.10 s** | 3.2 Mo | 52 |
| structs | Python | 1.65 s | 13.3 Mo | 46 |
| structs | JavaScript | 0.09 s | 75.6 Mo | 59 |
| tableaux | Azur | 0.14 s | 14.5 Mo | 81 |
| tableaux | Python | 3.52 s | 55.1 Mo | 54 |
| tableaux | JavaScript | 0.32 s | 204.0 Mo | 79 |
| melange | Azur | 0.35 s, puis **0.26 s** | 2.9 Mo | 77 |
| melange | Python | 2.82 s | 13.8 Mo | 70 |
| melange | JavaScript | 0.38 s | 71.4 Mo | 88 |

- `calcul` : suites de Collatz et ensemble de Mandelbrot.
- `strings` : deux millions de petits textes, puis un long texte construit par ajouts.
- `structs` : trois millions de nœuds d'arbres créés et libérés, puis 1000 billes.
- `tableaux` : nombres premiers, produit de matrices, tri rapide.
- `melange` : un jeu avec joueurs, objets, noms et recherches.

« Puis » donne la mesure de la v0.2.1. `calcul` et `tableaux` n'ont pas changé.

**Vitesse** : Azur est de 4 à 26 fois plus rapide que Python. Face à JavaScript, il gagne
sur `calcul` (4,8 fois), `tableaux` (2,3 fois), `strings` (1,7 fois) et `melange` (1,5
fois), et fait jeu égal sur `structs`.

**Pourquoi la v0.2 perdait sur `strings` et `structs`**, mesuré avec Callgrind :

| Cause | Correction en v0.2.1 |
| --- | --- |
| `string(n)` passait par `snprintf` : 45 % des instructions de `strings` | Conversion écrite à la main, 15 lignes |
| `a .. b .. c` créait un texte pour rien à chaque étape | Tous les morceaux sont collés d'un coup |
| Un appel de fonction pour chaque changement de compteur | Ce code est écrit en LLVM, qui le recopie sur place |

**Ce qui reste, sans le corriger** : `malloc` et `free` occupent la plus grande partie de
`structs`. Garder les petits objets libérés pour les réutiliser a été essayé : 23 % de moins
sur `structs`, mais 5 % de plus sur `strings` et `melange`. Surtout, Valgrind ne verrait plus
l'utilisation d'un objet déjà libéré, alors que c'est notre meilleur filet. De même,
`texte = texte .. x` recopie tout le texte à chaque tour : l'éviter demande de savoir que
personne d'autre ne tient ce texte. Pour un long texte, remplir un tableau puis appeler
`join` est bien plus rapide.

**Mémoire** : Azur utilise de 1,7 à 14,5 Mo. C'est de 4 à 7 fois moins que Python, et de
14 à 41 fois moins que JavaScript, dont le moteur pèse déjà lourd à vide.

**Longueur** : Python est le plus court partout. Au total, Azur fait 284 lignes, Python
226 et JavaScript 296. Les `end` et les types écrits expliquent l'essentiel de l'écart.

**Nombre d'essais de l'IA** : voir `docs/test-ia.md`.

**Depuis la v0.2.1** : la v0.3 ne change aucun de ces temps de plus de 1 %, la v0.4 aucun de
plus de 3 % (`tableaux`). Dès qu'un `pcall` est écrit quelque part, chaque appel est suivi
d'un test : `fib(40)`, qui ne fait que des appels, passe de 0,33 à 0,40 s (18 % de plus).

Pour refaire les mesures : `python3 benchmarks/mesurer.py`.
