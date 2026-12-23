// Rôle : regrouper tous les messages d'erreur du compilateur.
// Reçoit : le genre d'erreur, sa position et le texte fautif.
// Produit : un message en français sur stderr.

#include "diagnostic.h"

#include <stdio.h>

typedef struct {
    const char *code;
    const char *message;
} DiagnosticText;

// Un code publié ne change plus de sens : des outils peuvent s'y fier.
// E00xx : lexer. E09xx : ligne de commande et système.
static const DiagnosticText diagnostic_texts[] = {
    [DIAG_UNEXPECTED_CHARACTER] = {"E0001", "caractère inattendu"},
    [DIAG_INTEGER_TOO_LARGE] = {"E0002", "entier trop grand (maximum 9223372036854775807)"},
    [DIAG_MALFORMED_NUMBER] = {"E0003", "nombre mal écrit"},
    [DIAG_FLOAT_DIVISION] = {"E0004", "division float pas encore disponible, utilise // pour une division entière"},
    [DIAG_USAGE] = {"E0901", "utilisation : azur fichier.azr"},
    [DIAG_CANNOT_READ_FILE] = {"E0902", "lecture du fichier impossible"},
    [DIAG_OUT_OF_MEMORY] = {"E0903", "mémoire insuffisante"},
};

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

void diagnostic_report_source(const char *file, int line, int column,
                              DiagnosticKind kind,
                              const char *detail, size_t detail_length) {
    DiagnosticText text = diagnostic_texts[kind];

    fprintf(stderr, "%s:%d:%d: erreur %s : %s : ",
            file, line, column, text.code, text.message);
    print_detail(detail, detail_length);
    fputc('\n', stderr);
}

void diagnostic_report_tool(DiagnosticKind kind, const char *detail) {
    DiagnosticText text = diagnostic_texts[kind];

    fprintf(stderr, "azur: erreur %s : %s", text.code, text.message);
    if (detail != NULL) {
        fprintf(stderr, " : %s", detail);
    }
    fputc('\n', stderr);
}
