// Rôle : quatrième étape, traduire l'arbre en code machine avec LLVM.
// Reçoit : un programme accepté par le vérificateur.
// Produit : un fichier objet, ou le code LLVM sous forme de texte.
//
// Rien ici ne montre LLVM : tous ses appels restent dans codegen.c.

#ifndef AZUR_CODEGEN_H
#define AZUR_CODEGEN_H

#include "ast.h"

#include <stdbool.h>

// file est le nom du fichier source, cité par les erreurs à l'exécution.
// Ces fonctions renvoient false après avoir affiché un message.
bool codegen_write_object(const char *file, Program *program,
                          const char *object_path);

// Affiche sur stdout le code LLVM avant optimisation, plus facile à relier au
// code Azur.
bool codegen_print_llvm(const char *file, Program *program);

// À appeler une seule fois, à la fin du compilateur. LLVM réserve de la mémoire
// dès son chargement, même si on ne génère aucun code.
void codegen_shutdown(void);

#endif
