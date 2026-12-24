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
