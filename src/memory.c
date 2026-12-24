// Role: allocate memory in the compiler.
// Receives: a size in bytes.
// Produces: memory filled with zeros.

#include "memory.h"

#include "diagnostic.h"

#include <stdlib.h>

void *allocate(size_t size) {
    // calloc(1, 0) is allowed to return NULL without it being an error.
    void *memory = calloc(1, size > 0 ? size : 1);
    if (memory == NULL) {
        diagnostic_report_tool(DIAG_OUT_OF_MEMORY, NULL);
        exit(EXIT_FAILURE);
    }
    return memory;
}
