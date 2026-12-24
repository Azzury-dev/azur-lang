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
    DIAG_UNKNOWN_VARIABLE,
    DIAG_UNKNOWN_FUNCTION,
    DIAG_UNKNOWN_TYPE,
    DIAG_DUPLICATE_VARIABLE,
    DIAG_DUPLICATE_FUNCTION,
    DIAG_REDEFINED_BUILTIN,
    DIAG_MISSING_MAIN,
    DIAG_WRONG_MAIN,
    DIAG_WRONG_OPERAND,
    DIAG_WRONG_CONDITION,
    DIAG_WRONG_VALUE,
    DIAG_WRONG_ARGUMENT,
    DIAG_WRONG_RETURN,
    DIAG_ARGUMENT_COUNT,
    DIAG_NO_RESULT,
    DIAG_UNEXPECTED_RETURN_VALUE,
    DIAG_MISSING_RETURN_VALUE,
    DIAG_MISSING_RETURN,
    DIAG_MISPLACED_NOT,
    DIAG_NAME_OF_FUNCTION,
    DIAG_USAGE,
    DIAG_CANNOT_READ_FILE,
    DIAG_OUT_OF_MEMORY,
    DIAG_INTERNAL,
    DIAG_CANNOT_WRITE_FILE,
    DIAG_WRONG_EXTENSION,
    DIAG_LINKER_FAILED,
    DIAG_CANNOT_RUN,
} DiagnosticKind;

typedef struct {
    const char *file;
    int line;
    int column;
} SourcePosition;

// Morceau du fichier source. Il n'est pas terminé par '\0', car il pointe
// directement dans le fichier : d'où sa longueur.
typedef struct {
    const char *start;
    size_t length;
} SourceText;

// Défini dans ast.h, qui dépend lui-même de ce fichier.
struct Expression;

// Erreur simple, qui cite seulement le texte fautif.
void diagnostic_report_source(SourcePosition position, DiagnosticKind kind,
                              SourceText detail);

// Erreur du parser : il manque quelque chose avant found. Un texte vide
// signifie la fin du fichier. expected est le symbole manquant pour
// DIAG_EXPECTED_SYMBOL, NULL pour les autres genres.
void diagnostic_report_syntax(SourcePosition position, DiagnosticKind kind,
                              const char *expected,
                              SourceText found);

// Cas particulier du end oublié : rappelle quel bloc est resté ouvert.
void diagnostic_report_missing_end(SourcePosition position,
                                   const char *opener, int opener_line,
                                   SourceText found);

// Programme trop imbriqué pour le compilateur.
void diagnostic_report_too_deep(SourcePosition position, int maximum);

// Nom inconnu. suggestion est le nom le plus proche, ou un texte vide.
void diagnostic_report_unknown(SourcePosition position, DiagnosticKind kind,
                               SourceText name, SourceText suggestion);

// Nom déjà déclaré à la ligne first_line.
void diagnostic_report_duplicate(SourcePosition position, DiagnosticKind kind,
                                 SourceText name, int first_line);

// Mauvais type. subject est ce qui impose le type attendu : un opérateur, une
// variable, une fonction...
void diagnostic_report_type(SourcePosition position, DiagnosticKind kind,
                            SourceText subject,
                            const char *expected, const char *actual);

void diagnostic_report_argument_count(SourcePosition position, SourceText function,
                                      int expected, int actual);

// not a == b, avec des int. opposite est la comparaison contraire : ~= ici.
void diagnostic_report_misplaced_not(SourcePosition position,
                                     const struct Expression *left,
                                     const char *comparison, const char *opposite,
                                     const struct Expression *right);

// Erreur sans position dans le code. detail peut être NULL.
void diagnostic_report_tool(DiagnosticKind kind, const char *detail);

#endif
