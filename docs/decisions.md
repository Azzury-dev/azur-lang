# Décisions prises en autonomie

Chaque ligne est un point que la spec laissait flou. Critères : le plus simple,
proche de Lua, compatible avec un futur transpileur Luau.

## v0.1

| Sujet | Décision | Raison |
| --- | --- | --- |
| JSON : fichier illisible | Erreur E0902 dans le tableau, ligne 0 et colonne 0 | Un outil qui lit le JSON ne doit pas avoir à lire aussi stderr. |
| `break` | Toujours en dernier dans son bloc | Comme en Luau, et comme `return` dans Azur. |
| Compteur de `for` | `local i = ...` est permis dans le corps | Le corps est un bloc intérieur, comme en Lua. |
