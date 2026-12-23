// Rôle : deuxième étape, construire l'arbre du programme.
// Reçoit : le contenu d'un fichier .azr, qu'il fait découper par le lexer.
// Produit : un Program, ou des messages d'erreur sur stderr.

#ifndef AZUR_PARSER_H
#define AZUR_PARSER_H

#include "ast.h"

#include <stdbool.h>
#include <stddef.h>

// Renvoie true si le programme est bien écrit : l'appelant doit alors libérer
// program avec ast_free_program. Sinon, il n'y a rien à libérer.
// file ne sert qu'aux messages d'erreur.
bool parser_parse(const char *file, const char *source, size_t length,
                  Program *program);

#endif
