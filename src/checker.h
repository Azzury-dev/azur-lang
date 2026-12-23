// Rôle : troisième étape, vérifier les noms et les types.
// Reçoit : l'arbre construit par le parser.
// Produit : le même arbre avec ses types remplis, ou des messages d'erreur
//           sur stderr.

#ifndef AZUR_CHECKER_H
#define AZUR_CHECKER_H

#include "ast.h"

#include <stdbool.h>

// Renvoie true si le programme est correct. L'arbre reste à l'appelant dans
// tous les cas. file ne sert qu'aux messages d'erreur.
bool checker_check(const char *file, Program *program);

#endif
