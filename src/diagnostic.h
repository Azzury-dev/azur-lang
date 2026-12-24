// Rôle : afficher les erreurs du compilateur.
// Reçoit : le genre d'erreur, sa position et le texte concerné.
// Produit : un message en français sur stderr, ou du JSON sur stdout.

#ifndef AZUR_DIAGNOSTIC_H
#define AZUR_DIAGNOSTIC_H

#include <stdbool.h>
#include <stddef.h>

// Chaque genre a son code stable et son message dans diagnostic.c.
typedef enum {
    DIAG_UNEXPECTED_CHARACTER,
    DIAG_INTEGER_TOO_LARGE,
    DIAG_MALFORMED_NUMBER,
    DIAG_FLOAT_TOO_LARGE,
    DIAG_UNTERMINATED_STRING,
    DIAG_UNKNOWN_ESCAPE,
    DIAG_INVALID_CHARACTER,
    DIAG_EXPECTED_SYMBOL,
    DIAG_EXPECTED_NAME,
    DIAG_EXPECTED_TYPE,
    DIAG_EXPECTED_EXPRESSION,
    DIAG_EXPECTED_STATEMENT,
    DIAG_EXPECTED_ASSIGN_OR_CALL,
    DIAG_RETURN_NOT_LAST,
    DIAG_MISSING_END,
    DIAG_EXPECTED_DECLARATION,
    DIAG_TOO_DEEP,
    DIAG_BREAK_NOT_LAST,
    DIAG_CALL_WITH_DOT,
    DIAG_EXPECTED_LIBRARY,
    DIAG_LUA_FUNCTION,
    DIAG_WRONG_ARRAY_TYPE,
    DIAG_PARAMETER_WITHOUT_TYPE,
    DIAG_FOR_IN,
    DIAG_ANONYMOUS_FUNCTION,
    DIAG_PCALL_IN_EXPRESSION,
    DIAG_SEVERAL_VARIABLES,
    DIAG_PCALL_ARGUMENTS,
    DIAG_MISPLACED_CONTRACT,
    DIAG_IMPORT_NOT_FIRST,
    DIAG_WRONG_EXPORT,
    DIAG_EXPECTED_PATH,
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
    DIAG_BREAK_OUTSIDE_LOOP,
    DIAG_COUNTER_ASSIGNED,
    DIAG_WRONG_BOUND,
    DIAG_DUPLICATE_TYPE,
    DIAG_REDEFINED_TYPE,
    DIAG_DUPLICATE_FIELD,
    DIAG_UNKNOWN_FIELD,
    DIAG_MISSING_FIELD,
    DIAG_UNNAMED_FIELD,
    DIAG_TABLE_WITHOUT_TYPE,
    DIAG_UNEXPECTED_TABLE,
    DIAG_WRONG_FIELD_VALUE,
    DIAG_WRONG_FIELD_OWNER,
    DIAG_DOUBLE_OPTIONAL,
    DIAG_NIL_WITHOUT_TYPE,
    DIAG_ARRAY_OF_OPTIONAL,
    DIAG_NAMED_ELEMENT,
    DIAG_WRONG_ELEMENT,
    DIAG_WRONG_INDEXED,
    DIAG_WRONG_INDEX,
    DIAG_WRONG_SELF,
    DIAG_METHOD_IS_FIELD,
    DIAG_UNKNOWN_METHOD,
    DIAG_WRONG_RECEIVER,
    DIAG_C_TYPE_OUTSIDE,
    DIAG_NOT_A_C_TYPE,
    DIAG_WRONG_LIBRARY,
    DIAG_OPTIONAL_RECEIVER,
    DIAG_RESERVED_EXTERN,
    DIAG_CALL_IN_GLOBAL,
    DIAG_PROVIDED_METHOD,
    DIAG_GLOBAL_TOO_EARLY,
    DIAG_PCALL_FUNCTION,
    DIAG_PCALL_NO_RESULT,
    DIAG_PCALL_OUTSIDE,
    DIAG_IMPORT_NOT_FOUND,
    DIAG_IMPORT_CYCLE,
    DIAG_DUPLICATE_IMPORT,
    DIAG_NAME_OF_MODULE,
    DIAG_PRIVATE,
    DIAG_UNKNOWN_IN_MODULE,
    DIAG_METHOD_CONFLICT,
    DIAG_DIFFERENT_EXTERN,
    DIAG_WRONG_KEY_TYPE,
    DIAG_DICTIONARY_OF_OPTIONAL,
    DIAG_WRONG_KEY,
    DIAG_ENTRY_WITHOUT_KEY,
    DIAG_WRONG_PAIRS,
    DIAG_WRONG_WEAK,
    DIAG_UNKNOWN_ANY,
    DIAG_OPTIONAL_ANY,
    DIAG_DICTIONARY_FIELD,
    DIAG_USAGE,
    DIAG_CANNOT_READ_FILE,
    DIAG_OUT_OF_MEMORY,
    DIAG_INTERNAL,
    DIAG_CANNOT_WRITE_FILE,
    DIAG_WRONG_EXTENSION,
    DIAG_LINKER_FAILED,
    DIAG_CANNOT_RUN,
} DiagnosticKind;

// Les erreurs d'une compilation. À entourer de diagnostics_begin et
// diagnostics_end, qui ouvrent et ferment le tableau JSON.
typedef struct {
    const char *file;
    bool json;
    int count; // Nombre d'erreurs déjà signalées.
} Diagnostics;

void diagnostics_begin(const Diagnostics *diagnostics);
void diagnostics_end(const Diagnostics *diagnostics);

typedef struct {
    Diagnostics *diagnostics;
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
// signifie la fin du fichier.
void diagnostic_report_syntax(SourcePosition position, DiagnosticKind kind,
                              SourceText found);

// Comme la précédente, quand il manque un symbole précis.
void diagnostic_report_missing_symbol(SourcePosition position, const char *expected,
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
                                      int minimum, int maximum, int actual);

// not a == b, avec des nombres. opposite est la comparaison contraire, ~= ici, ou
// NULL s'il n'y en a pas.
void diagnostic_report_misplaced_not(SourcePosition position,
                                     const struct Expression *left,
                                     const char *comparison, const char *opposite,
                                     const struct Expression *right);

// Le fichier source lui-même est illisible.
void diagnostic_report_unreadable_file(Diagnostics *diagnostics);

// Erreur sans rapport avec le code source, toujours en texte. detail peut être
// NULL.
void diagnostic_report_tool(DiagnosticKind kind, const char *detail);

#endif
