// Role: suggest what can be written at the cursor, for azur lsp.
// Receives: a document, even one that is being written: "bob.".
// Produces: the suggestions and the help on the arguments, in JSON for the editor.

#ifndef AZUR_COMPLETION_H
#define AZUR_COMPLETION_H

#include "documents.h"
#include "text.h"

// Writes the list of the suggestions.
void completion_write(Text *output, const Documents *documents, const Document *document,
                      size_t offset);

// Writes the signature of the function whose arguments are being written, or null.
void completion_write_signature(Text *output, const Documents *documents,
                                const Document *document, size_t offset);

#endif
