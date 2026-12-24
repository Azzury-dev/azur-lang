# Azur pour une IA qui connaît Lua

Azur est un Lua typé, compilé en binaire natif. Tout ce qui n'est pas cité ici marche
comme en Lua : `elseif`, `return` sans valeur, `==` entre textes, tables partagées par
référence, `and` et `or` qui s'arrêtent dès que possible. Vérifie avec
`azur check main.azr --json`, lance avec `azur run main.azr`, mets en forme avec `azur fmt main.azr`.

## Un programme complet

```lua
type Joueur = { nom: string, pv: int, arme: string? }

local MAXIMUM = 100 -- Visible dans tout le fichier.

function Joueur.soigner(self: Joueur, soin: int)
  self.pv = self.pv + soin
  if self.pv > MAXIMUM then
    self.pv = MAXIMUM
  end
end

function chercher(joueurs: {Joueur}, nom: string): Joueur?
  for i = 1, #joueurs do
    if joueurs[i].nom == nom then
      return joueurs[i]
    end
  end
  return nil
end

function main()
  local joueurs: {Joueur} = {}
  joueurs[#joueurs + 1] = { nom = "Bob", pv = 50 } -- arme manque : elle vaut nil.
  local bob = chercher(joueurs, "Bob")
  if bob ~= nil then
    bob:soigner(20)
    print(bob.nom .. " : " .. string(bob.pv))
  end
end
```

## Règles

- Le programme commence par `function main()`, sans paramètre ni résultat. Rien ne
  s'exécute en dehors des fonctions. L'ordre des fonctions est libre.
- Chaque paramètre et chaque résultat a un type écrit. Une fonction renvoie au plus une
  valeur : pour en renvoyer plusieurs, déclare un `type`.
- `local x = 5` déduit le type, qui ne change plus. `local` est obligatoire.
- Textes entre guillemets doubles seulement. Commentaires : `--` sur une ligne.
- Types : `int`, `float`, `bool`, `string`, `T?` (T ou nil), `{T}` (tableau, `{{T}}` pour une
  grille), et les tables déclarées par `type Nom = { champ: type }`, hors des fonctions.
- Un `local` hors des fonctions peut contenir une table, mais son calcul ne peut pas appeler
  une fonction du même fichier.

## Ce qui change par rapport à Lua

- **Nombres** : `int` et `float` ne se mélangent jamais. `1` est un `int`, `1.0` un
  `float`. Convertis avec `float(n)` et `int(x)` (coupe vers zéro).
  `/` donne un `float`. `//` et `%` demandent des `int` et arrondissent vers le bas :
  `-7 // 2` vaut `-4`. Pas de `^`. `string(2.0)` donne `"2.0"`, sans format possible : pour
  2 décimales, calcule en centièmes avec `int(x * 100.0 + 0.5)`.
- **Textes** : `..` ne colle que des `string` : écris `"n = " .. string(n)`. Pas de `<`
  entre textes : pour l'ordre alphabétique, compare les `s:byte(i)`.
  Échappements : `\n \t \" \\` seulement.
- **Conditions** : `if`, `while`, `and`, `or`, `not` demandent des `bool`. Écris
  `if x ~= nil then`, pas `if x then`. `a and b or c` ne sert pas de choix : utilise `if`.
- **`print`** : un seul argument, `int`, `float`, `bool` ou `string`.
- **`T?`** : teste `nil` avant usage, dans une variable. Après `if x == nil then return end`,
  `x` est aussi un `T`. Il n'y a pas de `x or 0`. Pour un champ, copie d'abord :

```lua
type Noeud = { valeur: int, suivant: Noeud? }

function somme(debut: Noeud?): int
  local total = 0
  local ici = debut
  while ici ~= nil do
    total = total + ici.valeur
    ici = ici.suivant
  end
  return total
end

function main()
  local n: Noeud = { valeur = 1, suivant = { valeur = 2 } }
  local suivant = n.suivant -- Copie, puis test.
  if suivant ~= nil then
    print(suivant.valeur)
  end
  print(somme(n))
end
```

- **Tables** : `local p = { x = 1 }` est refusé, écris `local p: Point = { x = 1 }`. Le type
  vient aussi d'un paramètre, d'un champ ou du résultat de la fonction. `{ 1, 2, 3 }` se
  comprend seul.
- **Tableaux** : de `1` à `#t`. Lire ailleurs arrête le programme : pas de `nil`. Un tableau
  vide demande un type : `local t: {int} = {}`. On ajoute seulement à la
  case `#t + 1` : `t[#t + 1] = v`, et on retire seulement la dernière : `t[#t] = nil`. Il n'y a
  ni `table.insert`, ni `table.sort`.
- **Dictionnaires** : `local d: {[string]: int} = {}`, clés `string` ou `int`. `d[k]` est un
  `int?` : `local v = d[k]` puis `if v ~= nil then`. `d[k] = nil` retire, `#d` compte les clés.
  `d.nom` n'existe pas : écris `d["nom"]`.
- **Parcours** : `for k, v in pairs(d) do`, dans l'ordre d'ajout, sans ajouter de clé pendant
  ce temps, et `for i, v in ipairs(t) do`.
- **`any`** : `local j: any = { nom = "Bob", tags = { "a" } }`, puis `j.nom`, `j.tags[1]`. Mets une
  valeur dans une variable typée pour t'en servir : `local s: string = j.nom` s'arrête si le
  type est faux. `type(x)` donne `"int"`, `"float"`, `"string"`, `"bool"`, `"table"` ou `"nil"`.
- **Contrats**, facultatifs, entre la signature et le corps : `requires n > 0`, vérifié à
  l'entrée, et `ensures result >= 0`, vérifié au retour.
- **Modules** : `import "dossier/joueur" as joueur` en haut du fichier, chemin sans `.azr` et
  relatif au fichier. Puis `joueur.creer()` et le type `joueur.Joueur`. Le module marque
  `export` devant `function` ou `type`. Aucune variable ne doit s'appeler comme un module. Pas
  de `require`, pas de table renvoyée.
- **Cycles** : deux tables qui se désignent ne sont jamais libérées. Écris `weak parent: Noeud?`
  dans le `type` de l'enfant : le champ devient `nil` à la mort du parent.
- **Mathématiques** : déclare la fonction C, par exemple
  `extern "m" function sqrt(x: float): float`, puis appelle `sqrt(2.0)`.
- **Boucles** : `for i = 1, n do` et `for i = n, 1, -1 do`, avec des `int`. `while`. `break`
  et `return` sont toujours en dernier dans leur bloc. Pas de `repeat`, ni de `goto`.
- **Pas de** fonctions anonymes, de fermetures, de `+=`, ni de `local a, b = 1, 2`.
- **Erreurs** : `error("message")` prend un `string`. `pcall` s'écrit seulement ainsi :
  `local ok, resultat, message = pcall(f, x)`, ou `local ok, message = pcall(f, x)` si `f` ne
  renvoie rien. Après `if ok then`, `resultat` n'est pas `nil`. Après `if not ok then`,
  `message` ne l'est pas. `pcall` rattrape aussi un dépassement d'`int`, une division entière
  par zéro et un indice hors limites, qui sinon arrêtent le programme.

## Fonctions fournies

| Appel | Résultat |
| --- | --- |
| `string(x)`, `int(x)`, `float(n)` | Conversions. `int` prend un `float`, `float` un `int` |
| `#s`, `#t` | Nombre d'octets, nombre de cases |
| `s:sub(i, j)` | Comme en Lua, jamais d'erreur hors limites. `s:sub(i, i)` : une lettre |
| `s:find(texte)` | Position ou `nil` (`int?`). Pas de motifs |
| `s:split(" ")` | `{string}`. Deux séparateurs de suite donnent un texte vide `""` |
| `textes:join(",")` | Colle un `{string}`, plus rapide que `..` dans une boucle |
| `s:byte(i)` | Valeur de l'octet, `int?` : `nil` hors limites |
| `s:to_int()`, `s:to_float()` | `int?`, `float?`, ou `nil`. Espaces et signe permis. `"1.5"` n'est pas un `int` |
| `read_line()` | Ligne suivante sans son retour à la ligne, `string?`, `nil` à la fin |
| `program_args()` | Arguments du programme, `{string}` |

```lua
function trier(t: {int})
  for i = 2, #t do
    local valeur = t[i]
    local j = i - 1
    while j >= 1 and t[j] > valeur do
      t[j + 1] = t[j]
      j = j - 1
    end
    t[j + 1] = valeur
  end
end

function main()
  local nombres: {int} = {}
  local ligne = read_line()
  while ligne ~= nil do
    local n = ligne:to_int()
    if n ~= nil then
      nombres[#nombres + 1] = n
    end
    ligne = read_line()
  end
  trier(nombres)
  for i = 1, #nombres do
    print(nombres[i])
  end
end
```
