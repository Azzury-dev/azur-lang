// Role: say where things are as the editors do, for azur lsp.
// Receives: offsets in a text and paths.
// Produces: lines and columns that both start at 0, and addresses like file:///home/bob/main.azr.
//           And the reverse.

#ifndef AZUR_LOCATIONS_H
#define AZUR_LOCATIONS_H

#include "text.h"

#include <stddef.h>

// The editors count a column in UTF-16 units: 1 for most characters, 2 for an emoji.
typedef struct {
    int line;
    int character;
} Position;

Position position_of(const char *text, size_t offset);

// A position after the end of a line gives the end of this line.
size_t offset_of(const char *text, size_t length, Position position);

// Same for the line and the column of an error of azur, which start at 1 and count characters.
size_t offset_of_error(const char *text, size_t length, int line, int column);

// {"start": ..., "end": ...} in JSON.
void write_range(Text *output, const char *text, size_t start, size_t end);

// The caller must free the result. An address that is not one of a file is returned as it is.
char *path_from_uri(const char *uri);
char *uri_from_path(const char *path);

#endif
