// Role: rename a variable, a function, a field, a type or a module everywhere, for azur lsp.
// Receives: a place in a document, and the new name.
// Produces: the edits to make in each file, or the reason of a refusal. Changes no file itself.

#ifndef AZUR_RENAME_H
#define AZUR_RENAME_H

#include "documents.h"
#include "names.h"
#include "text.h"

// Can the name at place, in the source of the document's analysis, be renamed? Returns NULL if
// yes, after filling name. Otherwise returns the reason.
const char *rename_refusal(const Documents *documents, const Document *document,
                           const char *place, Name *name);

// Writes the edits in output, in the form of a WorkspaceEdit. Returns NULL if all goes well.
// Otherwise returns the reason of the refusal, which the caller must free.
char *rename_write(Text *output, const Documents *documents, const Document *document,
                   const char *place, const char *new_name);

#endif
