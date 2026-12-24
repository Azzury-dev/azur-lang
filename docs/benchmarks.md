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

## Test comparatif de la v0.2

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
| strings | Azur | 0.55 s | 2.2 Mo | 26 |
| strings | Python | 0.98 s | 12.1 Mo | 21 |
| strings | JavaScript | 0.37 s | 91.3 Mo | 24 |
| structs | Azur | 0.13 s | 3.2 Mo | 52 |
| structs | Python | 1.65 s | 13.3 Mo | 46 |
| structs | JavaScript | 0.09 s | 75.6 Mo | 59 |
| tableaux | Azur | 0.14 s | 14.5 Mo | 81 |
| tableaux | Python | 3.52 s | 55.1 Mo | 54 |
| tableaux | JavaScript | 0.32 s | 204.0 Mo | 79 |
| melange | Azur | 0.35 s | 2.9 Mo | 77 |
| melange | Python | 2.82 s | 13.8 Mo | 70 |
| melange | JavaScript | 0.38 s | 71.4 Mo | 88 |

- `calcul` : suites de Collatz et ensemble de Mandelbrot.
- `strings` : deux millions de petits textes, puis un long texte construit par ajouts.
- `structs` : trois millions de nœuds d'arbres créés et libérés, puis 1000 billes.
- `tableaux` : nombres premiers, produit de matrices, tri rapide.
- `melange` : un jeu avec joueurs, objets, noms et recherches.

**Vitesse** : Azur est de 1,8 à 26 fois plus rapide que Python. Face à JavaScript, il
gagne sur `calcul` (4,8 fois) et `tableaux` (2,3 fois), fait presque jeu égal sur
`melange`, et **perd sur `strings` et `structs`** (environ 1,5 fois plus lent).

**Pourquoi ces deux défaites** (hypothèses, pas encore mesurées) : chaque texte et
chaque struct demande un `malloc` puis un `free`, alors que JavaScript réserve sa mémoire
par gros blocs. De plus, `texte = texte .. x` recopie tout le texte à chaque ajout.

**Mémoire** : Azur utilise de 1,7 à 14,5 Mo. C'est de 4 à 7 fois moins que Python, et de
14 à 41 fois moins que JavaScript, dont le moteur pèse déjà lourd à vide.

**Longueur** : Python est le plus court partout. Au total, Azur fait 284 lignes, Python
226 et JavaScript 296. Les `end` et les types écrits expliquent l'essentiel de l'écart.

**Nombre d'essais de l'IA** : non mesuré sérieusement. Les cinq programmes Azur ont
compilé du premier coup, mais ils ont été écrits par l'IA qui venait d'écrire le
compilateur. Il faudrait refaire l'essai avec une IA qui ne connaît que le guide.

Pour refaire les mesures : `python3 benchmarks/mesurer.py`.
