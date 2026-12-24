// Rôle : charger tous les fichiers d'un programme.
// Reçoit : le chemin du fichier principal et celui du prélude.
// Produit : un Program dont chaque Module est lu, dans l'ordre où il faut les traiter.

#ifndef AZUR_MODULES_H
#define AZUR_MODULES_H

#include "ast.h"

#include <stdbool.h>

// Remplit program, qui doit être vide. Un module vient toujours après ceux qu'il importe : le
// prélude est le premier, le fichier principal le dernier. Renvoie false après avoir
// signalé une erreur. L'appelant doit libérer program dans tous les cas.
bool modules_load(Diagnostics *diagnostics, Program *program, const char *prelude_path,
                  const char *main_path);

// Lit un seul fichier, sans le prélude ni ses imports : assez pour azur fmt, pas pour
// checker_check.
bool modules_load_alone(Diagnostics *diagnostics, Program *program, const char *path);

#endif
