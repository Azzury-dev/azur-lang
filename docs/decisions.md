# Décisions prises en autonomie

Chaque ligne est un point que la spec laissait flou. Critères : le plus simple,
proche de Lua, compatible avec un futur transpileur Luau.

## v0.1

| Sujet | Décision | Raison |
| --- | --- | --- |
| JSON : fichier illisible | Erreur E0902 dans le tableau, ligne 0 et colonne 0 | Un outil qui lit le JSON ne doit pas avoir à lire aussi stderr. |
| `break` | Toujours en dernier dans son bloc | Comme en Luau, et comme `return` dans Azur. |
| Compteur de `for` | `local i = ...` est permis dans le corps | Le corps est un bloc intérieur, comme en Lua. |
| `1 / 0` | Donne `inf`, sans erreur | Comme en Lua et Luau : `/` est une opération sur des `float`. |
| `int(n)` avec un `int`, `float(x)` avec un `float` | Erreur de compilation | Une conversion inutile cache souvent une faute. |
| `1.` et `.5` | Refusés | Une seule façon d'écrire un nombre, et `1..2` reste lisible. |
