// Rôle : troisième étape, vérifier les noms et les types.
// Reçoit : l'arbre construit par le parser.
// Produit : le même arbre avec ses types remplis, ou des erreurs dans
//           diagnostics.

#ifndef AZUR_CHECKER_H
#define AZUR_CHECKER_H

#include "ast.h"

#include <stdbool.h>

// Renvoie true si le programme est correct. L'arbre reste à l'appelant dans
// tous les cas. Un programme à lancer a besoin de main. Un fichier que l'on vérifie seulement
// peut s'en passer s'il exporte quelque chose, car il est alors fait pour être importé.
bool checker_check(Diagnostics *diagnostics, Program *program, bool must_run);

#endif
