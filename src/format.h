// Role: rewrite a source with a regular layout, for azur fmt.
// Receives: a file read by the parser.
// Produces: the same program, with the same comments and other spaces.

#ifndef AZUR_FORMAT_H
#define AZUR_FORMAT_H

#include "ast.h"
#include "text.h"

// Changes only spaces, blank lines and x = x + 1, which becomes x += 1. Stops with an
// internal error rather than returning a text that would mean something else.
// The caller must free the bytes.
Text format_module(const Module *module);

#endif
