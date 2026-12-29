// Role: second step, build the program's tree.
// Receives: the content of an .azr file, which it has the lexer split.
// Produces: a filled Module, or errors in diagnostics.

#ifndef AZUR_PARSER_H
#define AZUR_PARSER_H

#include "ast.h"

#include <stdbool.h>

// Reads generic again, with element in place of T and key in place of K. key is NULL for an
// array. The caller stores the result in the tree.
Function *parser_parse_instance(Diagnostics *diagnostics, const Function *generic,
                                Type *element, Type *key, TypeList *types);

// Reads module->source. Returns false if the text is badly written: module is then
// incomplete. types receives the types created. If is_tolerant, module contains everything that
// could be read around the errors, with EXPRESSION_MISSING where a value is missing.
bool parser_parse(Diagnostics *diagnostics, Module *module, TypeList *types,
                  bool is_tolerant);

// lexer is just after "type NAME =". Is what follows another type, and not the fields of a struct?
bool parser_is_alias(Lexer lexer);

#endif
