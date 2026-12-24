# Test avec des IA neuves

Question : une IA qui n'a jamais vu Azur écrit-elle un programme juste, avec seulement
`docs/guide-ia.md` ? Mesuré le 24 décembre 2026.

## Méthode

- Deux tours de 8 exercices différents. Chaque exercice a de 10 à 17 tests cachés, qui
  comparent la sortie du programme.
- Une IA neuve par exercice en Azur. Une seule IA pour les 8 en Python, une autre pour les
  8 en JavaScript.
- En Azur, elle reçoit l'énoncé, le guide et `azur check --json`. Elle a pour consigne de
  ne lire ni `src/`, ni la spec, ni les exemples.
- Elle ne lance jamais son programme. Elle peut le vérifier autant qu'elle veut, puis le
  soumettre 6 fois au plus. Un programme de contrôle note chaque essai.
- Deux modèles : un grand (celui qui écrit le compilateur) et un petit (Haiku).
- Un essai en plus, **sans le guide**, avec le petit modèle : seuls les messages d'erreur
  l'aident.

Tour 1 : mots, parentheses, spirale, polonaise, inventaire, labyrinthe, romain, notes.
Tour 2, après amélioration du guide et des messages : anagrammes, ventes, vie, calcul,
banque, arbre, codage, meteo. Il est plus long que le premier.

## Résultats

« Refus » : nombre de vérifications qui ont trouvé une erreur. Lignes et caractères : total
des 8 solutions, sans les lignes vides ni les commentaires pour les lignes.

| Tour | Modèle | Langage | Réussis au 1er essai | Soumissions | Refus | Lignes | Caractères |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 1 | grand | Azur | 8 sur 8 | 8 | 0 | 455 | 11 418 |
| 1 | grand | Python | 8 sur 8 | 8 | 0 | 129 | 4 184 |
| 1 | grand | JavaScript | 8 sur 8 | 8 | 0 | 173 | 5 684 |
| 1 | petit | Azur | 8 sur 8 | 8 | 0 | 554 | 13 113 |
| 1 | petit | Python | 8 sur 8 | 8 | 0 | 188 | 6 025 |
| 1 | petit | JavaScript | 8 sur 8 | 8 | 0 | 233 | 7 065 |
| 2 | grand | Azur | 8 sur 8 | 8 | 2 | 638 | 15 845 |
| 2 | grand | Python | 8 sur 8 | 8 | 0 | 232 | 7 287 |
| 2 | grand | JavaScript | 8 sur 8 | 8 | 0 | 230 | 7 562 |
| 2 | petit | Azur | 8 sur 8 | 8 | 1 | 735 | 18 767 |
| 2 | petit | Python | 8 sur 8 | 8 | 0 | 307 | 9 502 |
| 2 | petit | JavaScript | 8 sur 8 | 8 | 0 | 405 | 12 299 |
| 1 | petit, sans guide | Azur | 8 sur 8 | 8 | 67 | | |
| 2 | petit, sans guide | Azur | 8 sur 8 | 8 | 66 | 681 | 18 423 |

## Ce que cela montre

- **Écrire juste : égalité.** Tout réussit du premier coup dans les trois langages. Ces
  exercices sont donc trop faciles pour départager les langages, et ne prouvent pas
  qu'Azur est meilleur.
- **Longueur : Azur perd nettement.** De 2,4 à 3,5 fois plus de lignes que Python, et de
  1,8 à 2,8 fois plus que JavaScript. Les benchmarks donnaient un écart bien plus faible,
  car leurs programmes étaient écrits de la même façon dans chaque langage.
- **Le guide compte beaucoup** : de 0 à 2 refus avec lui, plus de 60 sans lui.
- **Les nouveaux messages n'ont pas fait baisser les refus sans guide** : 67 puis 66. Le
  tour 2 est plus long, donc la comparaison n'est pas exacte, mais aucun gain n'est prouvé.
  La cause est visible : une erreur de syntaxe arrête la lecture, donc elles apparaissent
  une par une.

## Pourquoi Azur est plus long

D'après les solutions et les remarques des IA, par ordre d'importance :

1. Pas de dictionnaire : une recherche dans un tableau à chaque fois. Prévu en v0.4.
2. Pas de tri fourni : chaque programme réécrit le sien.
3. Pas de `<` entre textes : l'ordre alphabétique demande une dizaine de lignes.
4. `T?` sans valeur par défaut : `s:to_int()` demande un `if` là où Lua écrit `or 0`.
5. Pas de format de nombre (2 décimales), ni de fonction qui retire les espaces, ni
   d'inverse de `s:byte(i)`.

Les points 2 à 5 ne sont pas dans la spec : ils sont proposés dans `docs/decisions.md`.

## Erreurs fréquentes en Azur

Avec le guide, trois seulement : `"\r"`, qui n'existe pas (deux fois), et un `int?` comparé
à un `int` avec `==`. Sans le guide :

| Habitude | Réponse d'Azur depuis le tour 1 |
| --- | --- |
| `io.read()`, `table.insert(t, v)`, `tostring(x)`, `tonumber(s)` | L'équivalent en Azur |
| `string[]`, `list<int>` | « un tableau s'écrit {T} » |
| `for _, x in ipairs(t)`, fonction anonyme, paramètre sans type | Un message propre à chaque cas |
| `x or 0` sur un `T?` | « pour une valeur par défaut, utilise if » |
| `<` entre textes | « int attendu, string reçu » |
| `T?` utilisé sans test | « à tester avant avec ~= nil, dans une variable » |

## Changements faits après le tour 1

Le guide précise ce que les IA avaient dû deviner : `elseif`, références, textes vides de
`split`, arrondi de `//`, grilles `{{T}}`, `return` après un test de `nil`. Les messages
d'erreur reconnaissent les habitudes de Lua (table `lua_hints` de `src/diagnostic.c`).
Après le tour 2, le guide donne aussi les échappements et ce qu'accepte `to_int`.
