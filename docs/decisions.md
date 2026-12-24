# Décisions prises en autonomie

Chaque ligne est un point que la spec laissait flou. Critères : le plus simple,
proche de Lua, compatible avec un futur transpileur Luau.

## v0.1

| Sujet | Décision | Raison |
| --- | --- | --- |
| JSON : fichier illisible | Erreur E0902 dans le tableau, ligne 0 et colonne 0 | Un outil qui lit le JSON ne doit pas avoir à lire aussi stderr. |
