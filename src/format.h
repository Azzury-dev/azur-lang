// Role: rewrite a source with a regular layout, for azur fmt.
// Receives: a file read by the parser.
// Produces: the same program, with the same comments and other spaces.

#ifndef AZUR_FORMAT_H
#define AZUR_FORMAT_H

#include "ast.h"

#include <stddef.h>

typedef struct {
    char *bytes; // To free with free.
    size_t length;
    size_t capacity;
} FormattedText;

// Changes only spaces, blank lines and x = x + 1, which becomes x += 1. Stops with an
// internal error rather than returning a text that would mean something else.
FormattedText format_module(const Module *module);

#endif
