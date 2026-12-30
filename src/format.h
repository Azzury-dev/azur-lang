// Role: rewrite a source with a regular layout, for azur fmt.
// Receives: a file read by the parser.
// Produces: the same program, with the same comments and other spaces.

#ifndef AZUR_FORMAT_H
#define AZUR_FORMAT_H

#include "ast.h"
#include "text.h"

#include <stdbool.h>
#include <stddef.h>

// Changes only spaces, blank lines and x = x + 1, which becomes x += 1. Stops with an
// internal error rather than returning a text that would mean something else.
// The caller must free the bytes.
Text format_module(const Module *module);

// For a line being written, that starts at line_start, an offset in source: the number of steps
// that azur fmt would put before it. What follows is not looked at, and the program can be wrong.
// Returns false if the line does not start with "case", "else", "elseif" or "end": the author then
// puts it where they want.
bool format_line_indent(const char *source, size_t length, size_t line_start, size_t *indent);

#endif
