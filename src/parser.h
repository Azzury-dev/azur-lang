// Rôle : deuxième étape, construire l'arbre du programme.
// Reçoit : le contenu d'un fichier .azr, qu'il fait découper par le lexer.
// Produit : un Module rempli, ou des erreurs dans diagnostics.

#ifndef AZUR_PARSER_H
#define AZUR_PARSER_H

#include "ast.h"

#include <stdbool.h>
#include <stddef.h>

// Lit module->source, qui contient length octets. Renvoie false si le texte est mal
// écrit : module est alors incomplet. types reçoit les types créés.
bool parser_parse(Diagnostics *diagnostics, size_t length, Module *module,
                  TypeList *types);

#endif
