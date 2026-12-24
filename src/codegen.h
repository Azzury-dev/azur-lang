// Rôle : quatrième étape, traduire l'arbre en code machine avec LLVM.
// Reçoit : un programme accepté par le vérificateur.
// Produit : un fichier objet, ou le code LLVM sous forme de texte.
//
// Rien ici ne montre LLVM : tous ses appels restent dans codegen.c.

#ifndef AZUR_CODEGEN_H
#define AZUR_CODEGEN_H

#include "ast.h"

#include <stdbool.h>

// Ces fonctions renvoient false après avoir affiché un message. release demande un
// programme plus rapide, sans les contrats, mais plus long à compiler.
bool codegen_write_object(Program *program, const char *object_path, bool release);

// Affiche sur stdout le code LLVM avant optimisation, plus facile à relier au
// code Azur.
bool codegen_print_llvm(Program *program);

// À appeler une seule fois, à la fin du compilateur. LLVM réserve de la mémoire
// dès son chargement, même si on ne génère aucun code.
void codegen_shutdown(void);

#endif
