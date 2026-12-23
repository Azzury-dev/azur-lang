// Rôle : regrouper tous les messages d'erreur du compilateur.
// Reçoit : le genre d'erreur, sa position et le texte concerné.
// Produit : un message en français sur stderr.

#include "diagnostic.h"

#include <stdio.h>

typedef struct {
    const char *code;
    const char *message;
} DiagnosticText;

// Un code publié ne change plus de sens : des outils peuvent s'y fier.
// E000x : lexer. E001x : parser. E09xx : ligne de commande et système.
static const DiagnosticText diagnostic_texts[] = {
    [DIAG_UNEXPECTED_CHARACTER] = {"E0001", "caractère inattendu"},
    [DIAG_INTEGER_TOO_LARGE] = {"E0002", "entier trop grand (maximum 9223372036854775807)"},
    [DIAG_MALFORMED_NUMBER] = {"E0003", "nombre mal écrit"},
    [DIAG_FLOAT_DIVISION] = {"E0004", "division float pas encore disponible, utilise // pour une division entière"},
    // Ceux du parser sont suivis de « avant ... » : voir print_found.
    [DIAG_EXPECTED_SYMBOL] = {"E0010", "attendu"},
    [DIAG_EXPECTED_NAME] = {"E0011", "nom attendu"},
    [DIAG_EXPECTED_TYPE] = {"E0012", "type attendu"},
    [DIAG_EXPECTED_EXPRESSION] = {"E0013", "expression attendue"},
    [DIAG_EXPECTED_STATEMENT] = {"E0014", "instruction attendue"},
    [DIAG_EXPECTED_ASSIGN_OR_CALL] = {"E0015", "'=' ou '(' attendu"},
    [DIAG_RETURN_NOT_LAST] = {"E0016", "fin de bloc attendue après 'return'"},
    [DIAG_MISSING_END] = {"E0017", "'end' attendu pour fermer"},
    [DIAG_EXPECTED_FUNCTION] = {"E0018", "fonction attendue"},
    [DIAG_TOO_DEEP] = {"E0019", "code trop imbriqué ou expression trop longue, à découper"},
    [DIAG_USAGE] = {"E0901", "utilisation : azur [--tree] fichier.azr"},
    [DIAG_CANNOT_READ_FILE] = {"E0902", "lecture du fichier impossible"},
    [DIAG_OUT_OF_MEMORY] = {"E0903", "mémoire insuffisante"},
};

static void print_header(SourcePosition position, const char *code) {
    fprintf(stderr, "%s:%d:%d: erreur %s : ",
            position.file, position.line, position.column, code);
}

static void print_detail(const char *detail, size_t length) {
    unsigned char first = (unsigned char)detail[0];

    // Un caractère de contrôle serait invisible ou abîmerait le terminal.
    if (first < 0x20 || first == 0x7F) {
        fprintf(stderr, "octet 0x%02X", first);
        return;
    }
    fputc('\'', stderr);
    fwrite(detail, 1, length, stderr);
    fputc('\'', stderr);
}

// Fin commune aux messages du parser.
static void print_found(const char *found, size_t length) {
    fputs(" avant ", stderr);
    if (length == 0) {
        fputs("la fin du fichier", stderr);
    } else {
        print_detail(found, length);
    }
    fputc('\n', stderr);
}

void diagnostic_report_source(SourcePosition position, DiagnosticKind kind,
                              const char *detail, size_t detail_length) {
    DiagnosticText text = diagnostic_texts[kind];

    print_header(position, text.code);
    fprintf(stderr, "%s : ", text.message);
    print_detail(detail, detail_length);
    fputc('\n', stderr);
}

void diagnostic_report_syntax(SourcePosition position, DiagnosticKind kind,
                              const char *expected,
                              const char *found, size_t found_length) {
    DiagnosticText text = diagnostic_texts[kind];

    print_header(position, text.code);
    if (expected != NULL) {
        fprintf(stderr, "'%s' ", expected);
    }
    fputs(text.message, stderr);
    print_found(found, found_length);
}

void diagnostic_report_missing_end(SourcePosition position,
                                   const char *opener, int opener_line,
                                   const char *found, size_t found_length) {
    DiagnosticText text = diagnostic_texts[DIAG_MISSING_END];

    print_header(position, text.code);
    fprintf(stderr, "%s '%s' (ligne %d)", text.message, opener, opener_line);
    print_found(found, found_length);
}

void diagnostic_report_too_deep(SourcePosition position, int maximum) {
    DiagnosticText text = diagnostic_texts[DIAG_TOO_DEEP];

    print_header(position, text.code);
    fprintf(stderr, "%s (maximum %d niveaux)\n", text.message, maximum);
}

void diagnostic_report_tool(DiagnosticKind kind, const char *detail) {
    DiagnosticText text = diagnostic_texts[kind];

    fprintf(stderr, "azur: erreur %s : %s", text.code, text.message);
    if (detail != NULL) {
        fprintf(stderr, " : %s", detail);
    }
    fputc('\n', stderr);
}
