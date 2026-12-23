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
  - lexer.c : texte → jetons.
  - ast.c : nœuds de l'arbre, création, affichage et libération.
  - parser.c : jetons → arbre.
  - checker.c : noms et types.
  - codegen.c : arbre → fichier objet.
  - diagnostic.c : tous les messages d'erreur, en français.
- runtime/runtime.c : lié à chaque programme Azur (print, erreurs à l'exécution).
- Makefile : build, tests, Valgrind.
- Fonctions courtes (vise 40 lignes max), une seule tâche chacune.
- Noms explicites en anglais, commentaires en français.
- Les commentaires expliquent le pourquoi, pas ce que la ligne fait déjà.
- En haut de chaque fichier : son rôle, ce qu'il reçoit, ce qu'il produit.
- Pas de macros complexes, pas de variables globales modifiables.
- Pas de dépendance autre que LLVM et la libc.
- Tout appel à LLVM reste dans src/codegen.c.

## Méthode
- On fait uniquement la v0 : int, bool, local, fonctions, if, while, print.
  Détails dans la section « Détails de la v0 » de docs/spec.md.
- Ne pas implémenter % : Robin l'ajoutera à la fin de la v0.
- Une étape à la fois. À la fin de chacune : tests verts, commit,
  résumé court de ce qui a été fait, puis attends mon accord.
- Compile avec -Wall -Wextra -Werror. Zéro leak dans notre code sous Valgrind.
- Un changement met à jour le compilateur, un test et la spec.
- Tiens à jour docs/architecture.md : le trajet d'un programme dans le
  compilateur, et "comment ajouter un mot-clé, un opérateur, un type".
- Réponds en français, de façon courte et directe.
