# Décisions prises en autonomie

Chaque ligne est un point que la spec laissait flou. Critères : le plus simple,
proche de Lua, compatible avec un futur transpileur Luau.

Robin a validé les choix de la v0.1 et de la v0.2 le 24 décembre 2026.

## v0.1

| Sujet | Décision | Raison |
| --- | --- | --- |
| JSON : fichier illisible | Erreur E0902 dans le tableau, ligne 0 et colonne 0 | Un outil qui lit le JSON ne doit pas avoir à lire aussi stderr. |
| `break` | Toujours en dernier dans son bloc | Comme en Luau, et comme `return` dans Azur. |
| Compteur de `for` | `local i = ...` est permis dans le corps | Le corps est un bloc intérieur, comme en Lua. |
| `1 / 0` | Donne `inf`, sans erreur | Comme en Lua et Luau : `/` est une opération sur des `float`. |
| `int(n)` avec un `int`, `float(x)` avec un `float` | Erreur de compilation | Une conversion inutile cache souvent une faute. |
| `1.` et `.5` | Refusés | Une seule façon d'écrire un nombre, et `1..2` reste lisible. |
| `a .. b .. c` | Se lit de gauche à droite (de droite à gauche en Lua) | Le résultat est le même, et le parser reste uniforme. |
| `<` sur des `string` | Refusé | Non demandé, et l'ordre des lettres accentuées mérite une vraie décision. |
| `string("a")` | Erreur de compilation | Conversion inutile, comme `int(n)`. |
| Texte sur plusieurs lignes | Refusé | Un guillemet oublié est alors signalé sur la bonne ligne. |
| Octet nul dans un texte | Refusé | Les textes peuvent ainsi être donnés tels quels aux bibliothèques C. |
| `1e-400` | Devient `0.0`, sans erreur | Comme en Lua : un nombre trop petit est arrondi, comme tout `float`. |

## v0.2

| Sujet | Décision | Raison |
| --- | --- | --- |
| Mot `type` | Mot-clé, jamais un nom | Une seule règle simple. Un champ ne peut donc pas s'appeler `type`. |
| `local p = { x = 1 }` | Erreur : type à préciser | Deviner la struct d'après ses champs serait ambigu et fragile. |
| `==` entre tables | Compare la référence | Comme en Lua et Luau. |
| `print` d'une table | Refusé | Lua affiche une adresse, ce qui n'aide personne. |
| Test de `nil` sur un champ | Ne compte pas, il faut une variable | Un appel pourrait modifier le champ entre le test et l'utilisation. |
| `x == 5` avec `x: int?` | Erreur, tester `nil` d'abord | Une seule façon d'utiliser un `T?`. |
| Champ `T?` absent d'une table | Vaut `nil` | Comme en Lua, sans risque puisque le type le dit. |
| Cycles entre tables | Fuite connue jusqu'à `weak` (v0.4) | Prévu par la spec. |
| `t[#t + 1] = v` et `t[#t] = nil` | Seules façons d'ajouter et de retirer | Écriture habituelle en Lua et Luau, sans fonction à ajouter. |
| `{T?}` | Refusé | `t[#t] = nil` voudrait dire deux choses, et `#t` serait ambigu comme en Lua. |
| Type de `{ 1, 2 }` | Celui de la première valeur | Simple à prévoir : les autres doivent suivre. |
| `Joueur.soigner(bob, 20)` | Refusé, seul `bob:soigner(20)` existe | Une seule façon d'écrire chaque chose. |
| Fonction rangée dans un type sans `self` (constructeur) | Refusée | Une fonction ordinaire suffit : `creerJoueur("Bob")`. |
| Méthode du nom d'un champ | Refusée | En Luau, le champ cacherait la méthode. |
| `c_string` renvoyé par le C | Devient `string?`, copié | Le C renvoie souvent `NULL`, et on ne sait pas à qui appartient l'original. |
| `int`, `float`, `bool` dans `extern` | Permis en plus de `c_int` et `c_string` | `int64_t`, `double` et `bool` du C ont exactement la même forme. |
| Dossier d'une bibliothèque | Variable `LIBRARY_PATH`, déjà comprise par GCC | Aucune option à ajouter à `azur`. |
| Variable `T?` modifiée dans une boucle | Redevient un `T?` dès le début de la boucle | Règle prudente et simple : une seule lecture de la boucle suffit. |

## v0.2.1

| Sujet | Décision | Raison |
| --- | --- | --- |
| Bibliothèque standard | `runtime/prelude.azr`, compilé avec chaque programme | La spec la veut en Azur autant que possible, et une fonction s'y ajoute en quelques lignes. |
| Derniers paramètres `T?` | Peuvent manquer dans un appel | Comme en Luau, et comme les champs `T?` d'une table. Nécessaire pour `s:sub(i)`. |
| `s:find` | Texte exact, renvoie seulement le début (`int?`) | Les motifs de Lua sont un petit langage à part. La fin se calcule avec `#`. |
| Conversion d'un texte | `s:to_int()` et `s:to_float()` | `int(x)` renverrait tantôt `int`, tantôt `int?`. |
| `join` et `byte` | Ajoutés avec `split` et `sub` | Coller beaucoup de textes avec `..` est lent, et comparer des lettres demande leur valeur. |
| Arguments | `program_args()`, sans le nom du programme | `arg` de Lua serait une variable globale. |
| `local` de fichier | Son calcul ne peut pas appeler une fonction du même fichier | Cette fonction pourrait lire un `local` qui n'a pas encore de valeur. |
| Récursion infinie | Signal intercepté, message sans ligne | Un contrôle à chaque appel ralentissait `fib(40)` de 22 %. |
| `return f(n)` | Ne devient jamais une boucle, contrairement à Lua | Sinon une récursion infinie, erreur fréquente, tournerait sans rien dire. |
| Compteurs écrits en LLVM | `retain` et `release` sont dans `codegen.c`, pas dans `runtime.c` | 21 % de moins sur `structs`, pour une quarantaine de lignes. |
| Réserve de petits objets | Pas ajoutée | Gain sur un seul benchmark, et Valgrind ne verrait plus les objets utilisés après leur libération. |

### Proposé après la v0.2.1, à valider

Tirés du test avec des IA (`docs/test-ia.md`). Rien n'est fait, car la spec ne les prévoit pas
ou dit le contraire.

- `<` et les autres comparaisons entre textes, octet par octet. La spec les refuse.
- Un tri fourni pour les tableaux. Sans fonction en paramètre, seulement pour `{int}`,
  `{float}` et `{string}`.
- Un format à N décimales, une fonction qui retire les espaces autour d'un texte, l'inverse de
  `s:byte(i)`, et l'échappement `\r`.

## v0.3

| Sujet | Décision | Raison |
| --- | --- | --- |
| Méthode de `pcall` | Après chaque appel, un test : la fonction appelée a-t-elle échoué ? Si oui, on rend ses objets et on revient | Du code ordinaire, sans `longjmp` ni table d'exceptions, qui marchera aussi sous Windows. |
| Coût de `pcall` | Ces tests n'existent que si le programme contient un `pcall` | `fib(40)` : aucun ralentissement sans `pcall`, 18 % avec. Au plus 4 % sur les benchmarks. |
| Forme de `pcall` | Seulement `local ok, résultat, message = pcall(f, x)` | Azur n'a ni fonction en valeur, ni plusieurs valeurs ailleurs. `pcall` est donc un mot-clé. |
| Message rattrapé | Sans code ni position | C'est le texte donné à `error`, à montrer tel quel. Lua y ajoute la position. |
| `ok` vrai ou faux | Dit si le résultat et le message valent `nil` | L'exemple de la spec, `if not ok then print(message) end`, doit compiler. |
| Texte d'un contrat | La condition telle qu'elle est écrite dans le fichier | L'auteur la retrouve d'une simple recherche. |
| `requires x ~= nil` | N'apprend rien au compilateur | Sinon `--release`, qui retire ce contrôle, rendrait le programme faux. |
| `--release` | Garde tous les contrôles sauf les contrats | Prudent en attendant ta décision sur `--unchecked`. Gain mesuré : 3 % au plus. |
| Chemin d'un import | À partir du fichier qui l'écrit, sans `.azr` | Le programme marche depuis n'importe quel dossier. |
| `export` | Pas sur un `local` | Un module garde la maîtrise de ses variables. On peut l'ajouter plus tard sans rien casser. |
| Méthode exportée | Suit son type partout | Sinon `joueur.arme:frapper()` obligerait à importer `arme` sans le citer. |
| Type privé dans une fonction exportée | Permis | Sert à cacher des détails. Le refuser obligerait à tout exporter. |

## v0.4

| Sujet | Décision | Raison |
| --- | --- | --- |
| Ordre de `pairs` | L'ordre d'ajout | Le même programme affiche toujours la même chose. Lua ne promet aucun ordre, donc rien n'est cassé. |
| Clé ajoutée pendant `pairs` | Erreur E0213, à l'exécution | En Lua, le parcours devient imprévisible. Une erreur claire vaut mieux. |
| `#d` | Nombre de clés | Utile, et gratuit : ce nombre est déjà connu. Un transpileur Luau devra le compter avec une fonction. |
| Clés permises | `string` et `int` | Une table comme clé se comparerait par adresse, et un `float` pose le problème de `nan`. |
| Méthode de `weak` | Le champ contient l'adresse d'un petit objet compté, qui connaît la struct et l'oublie à sa mort | Le comptage ordinaire ne change pas. Seules les structs visées par un champ `weak` ont 8 octets de plus. |
| Où écrire `weak` | Seulement devant un champ `T?`, avec `T` une struct | C'est le cas de la spec, un parent et ses enfants. |
| `x + y` entre deux `any` | Refusé à la compilation | Le résultat serait lui-même inconnu. Un `local n: int = x` avant suffit, et rend l'erreur plus précise. |
| Contenu d'un `any` | Types simples et tables écrites sur place, pas de struct | Une struct n'a pas le nom de ses champs à l'exécution. L'ajouter coûterait de la mémoire à toutes. |
| `type(x)` | Une fonction, bien que `type` soit un mot-clé | Même écriture qu'en Lua. Elle distingue `int` et `float`, que Lua appelle `number`. |
| `#x` pour une table `any` | Nombre de clés | Même règle que pour un dictionnaire. Pour une liste sans trou, c'est aussi la réponse de Lua. |
| Retours à la ligne et `azur fmt` | Il garde ceux de l'auteur | Couper les lignes demande beaucoup de règles, et change la présentation choisie pour une table. |
| `azur fmt` travaille sur | Les jetons, pas l'arbre | L'arbre n'a ni les commentaires ni les parenthèses. |
| Sûreté de `azur fmt` | Il relit son résultat, et s'arrête si un jeton ou un commentaire a changé | Un bug de présentation ne doit jamais abîmer un source. |
