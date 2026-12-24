// Rôle : troisième étape, vérifier les noms et les types.
// Reçoit : l'arbre construit par le parser.
// Produit : le même arbre avec ses types remplis, ou des erreurs dans
//           diagnostics.

#ifndef AZUR_CHECKER_H
#define AZUR_CHECKER_H

#include "ast.h"

#include <stdbool.h>

// Renvoie true si le programme est correct. L'arbre reste à l'appelant dans
// tous les cas.
bool checker_check(Diagnostics *diagnostics, Program *program);

#endif
