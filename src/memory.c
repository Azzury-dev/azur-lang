// Rôle : réserver de la mémoire dans le compilateur.
// Reçoit : une taille en octets.
// Produit : de la mémoire remplie de zéros.

#include "memory.h"

#include "diagnostic.h"

#include <stdlib.h>

void *allocate(size_t size) {
    // calloc(1, 0) a le droit de renvoyer NULL sans que ce soit une erreur.
    void *memory = calloc(1, size > 0 ? size : 1);
    if (memory == NULL) {
        diagnostic_report_tool(DIAG_OUT_OF_MEMORY, NULL);
        exit(EXIT_FAILURE);
    }
    return memory;
}
