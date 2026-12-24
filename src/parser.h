// Role: second step, build the program's tree.
// Receives: the content of an .azr file, which it has the lexer split.
// Produces: a filled Module, or errors in diagnostics.

#ifndef AZUR_PARSER_H
#define AZUR_PARSER_H

#include "ast.h"

#include <stdbool.h>

// Reads module->source. Returns false if the text is badly written: module is then
// incomplete. types receives the types created.
bool parser_parse(Diagnostics *diagnostics, Module *module, TypeList *types);

#endif
