// Rôle : afficher les erreurs du compilateur.
// Reçoit : le genre d'erreur, sa position et le texte concerné.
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
    DIAG_EXPECTED_SYMBOL,
    DIAG_EXPECTED_NAME,
    DIAG_EXPECTED_TYPE,
    DIAG_EXPECTED_EXPRESSION,
    DIAG_EXPECTED_STATEMENT,
    DIAG_EXPECTED_ASSIGN_OR_CALL,
    DIAG_RETURN_NOT_LAST,
    DIAG_MISSING_END,
    DIAG_EXPECTED_FUNCTION,
    DIAG_TOO_DEEP,
    DIAG_USAGE,
    DIAG_CANNOT_READ_FILE,
    DIAG_OUT_OF_MEMORY,
} DiagnosticKind;

typedef struct {
    const char *file;
    int line;
    int column;
} SourcePosition;

// Les textes detail et found ne sont pas terminés par '\0', car ils pointent
// directement dans le fichier source : d'où leur longueur à côté.

// Erreur du lexer. detail est le texte fautif.
void diagnostic_report_source(SourcePosition position, DiagnosticKind kind,
                              const char *detail, size_t detail_length);

// Erreur du parser : il manque quelque chose avant found. Une longueur de 0
// signifie la fin du fichier. expected est le symbole manquant pour
// DIAG_EXPECTED_SYMBOL, NULL pour les autres genres.
void diagnostic_report_syntax(SourcePosition position, DiagnosticKind kind,
                              const char *expected,
                              const char *found, size_t found_length);

// Cas particulier du end oublié : rappelle quel bloc est resté ouvert.
void diagnostic_report_missing_end(SourcePosition position,
                                   const char *opener, int opener_line,
                                   const char *found, size_t found_length);

// Programme trop imbriqué pour le compilateur.
void diagnostic_report_too_deep(SourcePosition position, int maximum);

// Erreur sans position dans le code. detail peut être NULL.
void diagnostic_report_tool(DiagnosticKind kind, const char *detail);

#endif
