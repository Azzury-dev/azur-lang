// Rôle : afficher les erreurs du compilateur.
// Reçoit : le genre d'erreur, sa position et le texte fautif.
// Produit : un message en français sur stderr.

#ifndef AZUR_DIAGNOSTIC_H
#define AZUR_DIAGNOSTIC_H

#include <stddef.h>

// Chaque genre a son code stable et son message dans diagnostic.c.
typedef enum {
    DIAG_UNEXPECTED_CHARACTER,
    DIAG_INTEGER_TOO_LARGE,
    DIAG_MALFORMED_NUMBER,
    DIAG_FLOAT_DIVISION,
    DIAG_USAGE,
    DIAG_CANNOT_READ_FILE,
    DIAG_OUT_OF_MEMORY,
} DiagnosticKind;

// Erreur dans le code source. detail est le texte fautif : il n'est pas
// terminé par '\0', car il pointe directement dans le fichier source.
void diagnostic_report_source(const char *file, int line, int column,
                              DiagnosticKind kind,
                              const char *detail, size_t detail_length);

// Erreur sans position dans le code. detail peut être NULL.
void diagnostic_report_tool(DiagnosticKind kind, const char *detail);

#endif
