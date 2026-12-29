// Role: azur lsp, the server that editors start to understand Azur.
// Receives: the messages of the Language Server Protocol, on the standard input.
// Produces: the answers and the errors of the open files, on the standard output.

#ifndef AZUR_LSP_H
#define AZUR_LSP_H

#include <stdbool.h>

// Runs until the editor asks to stop, or disappears. Returns true if it asked properly.
bool lsp_run(void);

#endif
