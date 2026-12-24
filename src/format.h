// Role: rewrite a source with a regular layout, for azur fmt.
// Receives: the text of an .azr file that the parser accepts.
// Produces: the same program, with the same comments and other spaces.

#ifndef AZUR_FORMAT_H
#define AZUR_FORMAT_H

#include <stddef.h>

typedef struct {
    char *bytes; // To free with free.
    size_t length;
    size_t capacity;
} FormattedText;

// Changes only spaces and blank lines. Stops with an internal error
// rather than returning a text that would mean something else.
FormattedText format_source(const char *source, size_t length);

#endif
