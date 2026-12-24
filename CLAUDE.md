# Azur
Langage compilé, syntaxe style Lua, fichiers .azr.
Compilateur en C (C17) avec LLVM, Linux d'abord.
La référence est docs/spec.md. Si le code et la spec divergent, signale-le.

## Rôle
Claude écrit tout le code. Robin le relit et doit pouvoir le maintenir
et le modifier seul. En cas de doute, choisis la solution la plus simple
à comprendre, pas la plus maligne.

## Code lisible
- Un fichier = une étape. Dans src/ :
  - main.c : ligne de commande, enchaîne les étapes, lance le linker.
  - memory.c : réservation de mémoire du compilateur.
  - lexer.c : texte → jetons.
  - ast.c : nœuds de l'arbre, création, affichage et libération.
  - types.c : création, comparaison et libération des types.
  - parser.c : jetons → arbre.
  - modules.c : charge le fichier du programme et ceux qu'il importe.
  - checker.c : noms et types.
  - codegen.c : arbre → fichier objet.
  - format.c : azur fmt, remet un source en forme.
  - diagnostic.c : tous les messages d'erreur, en français.
- runtime/prelude.azr : fonctions fournies par Azur, écrites en Azur.
- runtime/runtime.c : lié à chaque programme Azur (print, erreurs à l'exécution).
- Makefile : build, tests, Valgrind.
- examples/ : programmes à essayer. benchmarks/ : test comparatif et ses mesures.
- Fonctions courtes (vise 40 lignes max), une seule tâche chacune.
- Noms explicites en anglais, commentaires en français.
- Les commentaires expliquent le pourquoi, pas ce que la ligne fait déjà.
- En haut de chaque fichier : son rôle, ce qu'il reçoit, ce qu'il produit.
- Pas de macros complexes, pas de variables globales modifiables.
- Pas de dépendance autre que LLVM et la libc.
- Tout appel à LLVM reste dans src/codegen.c.

## Méthode
- Travail en autonomie jusqu'à la fin de la v0.4, sans attendre d'accord entre
  les étapes : v0.2.1 (textes, clavier, local de fichier, récursion infinie), test
  avec une IA et docs/guide-ia.md, vitesse, v0.3 (error, pcall, contrats, modules),
  v0.4 (dictionnaires, any, weak, azur fmt).
- Un commit par fonctionnalité. make test et make asan verts avant chaque
  commit, make valgrind avant chaque tag.
- Aucune mention de Claude ni de Co-Authored-By dans les commits et les pull requests.
  Robin est le seul auteur.
- Tags locaux v0.2.1, v0.3 et v0.4, après relecture par un sous-agent (bugs,
  fuites, code trop compliqué). Pas de push, pas de sudo.
- Avant chaque tag, relance benchmarks/mesurer.py et signale les ralentissements.
- Ne jamais affaiblir ni supprimer un test pour le faire passer.
- Point flou : la solution la plus simple, proche de Lua et compatible avec un
  futur transpileur Luau. La noter dans docs/decisions.md avec sa raison.
- Tenir docs/progress.md à jour : une nouvelle session doit pouvoir reprendre.
- S'arrêter seulement si un choix contredit la spec, si un bug résiste à trois
  approches, ou s'il faut installer un paquet.
- Aucune fuite dans les programmes compilés, même avec return ou break au milieu
  d'une boucle.
- Compile avec -Wall -Wextra -Werror. Zéro leak dans notre code sous Valgrind.
- Un changement met à jour le compilateur, un test et la spec.
- Tiens à jour docs/architecture.md : le trajet d'un programme dans le
  compilateur, et "comment ajouter un mot-clé, un opérateur, un type".
- Réponds en français, de façon courte et directe.
