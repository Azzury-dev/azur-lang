// Rôle : regrouper tous les messages d'erreur du compilateur.
// Reçoit : le genre d'erreur, sa position et le texte concerné.
// Produit : un message en français sur stderr.

#include "diagnostic.h"

#include "ast.h"

#include <stdio.h>

typedef struct {
    const char *code;
    const char *message;
} DiagnosticText;

// Un code publié ne change plus de sens : des outils peuvent s'y fier.
// E000x : lexer. E001x : parser. E01xx : vérificateur.
// E02xx : erreurs à l'exécution, dans runtime.c. E09xx : commande et système.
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
    [DIAG_UNKNOWN_VARIABLE] = {"E0101", "variable inconnue"},
    [DIAG_UNKNOWN_FUNCTION] = {"E0102", "fonction inconnue"},
    [DIAG_UNKNOWN_TYPE] = {"E0103", "type inconnu"},
    [DIAG_DUPLICATE_VARIABLE] = {"E0104", "variable déjà déclarée dans ce bloc"},
    [DIAG_DUPLICATE_FUNCTION] = {"E0105", "fonction déjà définie"},
    [DIAG_REDEFINED_BUILTIN] = {"E0106", "fonction fournie par Azur, impossible à redéfinir"},
    [DIAG_MISSING_MAIN] = {"E0107", "fonction obligatoire absente"},
    [DIAG_WRONG_MAIN] = {"E0108", "cette fonction ne doit avoir ni paramètre ni type de retour"},
    // Suivis du sujet et des deux types : voir diagnostic_report_type.
    [DIAG_WRONG_OPERAND] = {"E0109", "mauvais type pour l'opérateur"},
    [DIAG_WRONG_CONDITION] = {"E0110", "mauvais type pour la condition de"},
    [DIAG_WRONG_VALUE] = {"E0111", "mauvais type pour la variable"},
    [DIAG_WRONG_ARGUMENT] = {"E0112", "mauvais type pour un argument de"},
    [DIAG_WRONG_RETURN] = {"E0113", "mauvais type pour la valeur renvoyée par"},
    [DIAG_ARGUMENT_COUNT] = {"E0114", "mauvais nombre d'arguments pour"},
    [DIAG_NO_RESULT] = {"E0115", "cette fonction ne renvoie rien, son résultat est inutilisable"},
    [DIAG_UNEXPECTED_RETURN_VALUE] = {"E0116", "valeur renvoyée par une fonction sans type de retour"},
    [DIAG_MISSING_RETURN_VALUE] = {"E0117", "'return' sans valeur dans une fonction qui doit en renvoyer une"},
    [DIAG_MISSING_RETURN] = {"E0118", "'return' manquant sur au moins un chemin de la fonction"},
    [DIAG_MISPLACED_NOT] = {"E0119", "'not' s'applique seulement à"},
    [DIAG_NAME_OF_FUNCTION] = {"E0120", "ce nom est déjà celui d'une fonction"},
    [DIAG_USAGE] = {"E0901", "utilisation : azur COMMANDE fichier.azr\n"
                   "  build   crée l'exécutable\n"
                   "  run     compile puis lance\n"
                   "  check   vérifie sans compiler\n"
                   "  --tree  affiche l'arbre\n"
                   "  --llvm  affiche le code LLVM"},
    [DIAG_CANNOT_READ_FILE] = {"E0902", "lecture du fichier impossible"},
    [DIAG_OUT_OF_MEMORY] = {"E0903", "mémoire insuffisante"},
    [DIAG_INTERNAL] = {"E0904", "erreur interne du compilateur"},
    [DIAG_CANNOT_WRITE_FILE] = {"E0905", "écriture du fichier impossible"},
    [DIAG_WRONG_EXTENSION] = {"E0906", "le nom du fichier doit finir par .azr"},
    [DIAG_LINKER_FAILED] = {"E0907", "le linker (cc) est absent ou a échoué, exécutable non créé"},
    [DIAG_CANNOT_RUN] = {"E0908", "lancement du programme impossible"},
};

static void print_header(SourcePosition position, const char *code) {
    fprintf(stderr, "%s:%d:%d: erreur %s : ",
            position.file, position.line, position.column, code);
}

static void print_quoted(SourceText text) {
    unsigned char first = (unsigned char)text.start[0];

    // Un caractère de contrôle serait invisible ou abîmerait le terminal.
    if (first < 0x20 || first == 0x7F) {
        fprintf(stderr, "octet 0x%02X", first);
        return;
    }
    fputc('\'', stderr);
    fwrite(text.start, 1, text.length, stderr);
    fputc('\'', stderr);
}

// Fin commune aux messages du parser.
static void print_found(SourceText found) {
    fputs(" avant ", stderr);
    if (found.length == 0) {
        fputs("la fin du fichier", stderr);
    } else {
        print_quoted(found);
    }
    fputc('\n', stderr);
}

void diagnostic_report_source(SourcePosition position, DiagnosticKind kind,
                              SourceText detail) {
    DiagnosticText text = diagnostic_texts[kind];

    print_header(position, text.code);
    fprintf(stderr, "%s : ", text.message);
    print_quoted(detail);
    fputc('\n', stderr);
}

void diagnostic_report_syntax(SourcePosition position, DiagnosticKind kind,
                              const char *expected,
                              SourceText found) {
    DiagnosticText text = diagnostic_texts[kind];

    print_header(position, text.code);
    if (expected != NULL) {
        fprintf(stderr, "'%s' ", expected);
    }
    fputs(text.message, stderr);
    print_found(found);
}

void diagnostic_report_missing_end(SourcePosition position,
                                   const char *opener, int opener_line,
                                   SourceText found) {
    DiagnosticText text = diagnostic_texts[DIAG_MISSING_END];

    print_header(position, text.code);
    fprintf(stderr, "%s '%s' (ligne %d)", text.message, opener, opener_line);
    print_found(found);
}

void diagnostic_report_too_deep(SourcePosition position, int maximum) {
    DiagnosticText text = diagnostic_texts[DIAG_TOO_DEEP];

    print_header(position, text.code);
    fprintf(stderr, "%s (maximum %d niveaux)\n", text.message, maximum);
}

void diagnostic_report_unknown(SourcePosition position, DiagnosticKind kind,
                               SourceText name, SourceText suggestion) {
    DiagnosticText text = diagnostic_texts[kind];

    print_header(position, text.code);
    fprintf(stderr, "%s : ", text.message);
    print_quoted(name);
    if (suggestion.length > 0) {
        fputs(", essaie ", stderr);
        print_quoted(suggestion);
    }
    fputc('\n', stderr);
}

void diagnostic_report_duplicate(SourcePosition position, DiagnosticKind kind,
                                 SourceText name, int first_line) {
    DiagnosticText text = diagnostic_texts[kind];

    print_header(position, text.code);
    fprintf(stderr, "%s : ", text.message);
    print_quoted(name);
    fprintf(stderr, " (ligne %d)\n", first_line);
}

void diagnostic_report_type(SourcePosition position, DiagnosticKind kind,
                            SourceText subject,
                            const char *expected, const char *actual) {
    DiagnosticText text = diagnostic_texts[kind];

    print_header(position, text.code);
    fprintf(stderr, "%s ", text.message);
    print_quoted(subject);
    fprintf(stderr, " : %s attendu, %s reçu\n", expected, actual);
}

void diagnostic_report_argument_count(SourcePosition position, SourceText function,
                                      int expected, int actual) {
    DiagnosticText text = diagnostic_texts[DIAG_ARGUMENT_COUNT];

    print_header(position, text.code);
    fprintf(stderr, "%s ", text.message);
    print_quoted(function);
    fprintf(stderr, " : %d attendu(s), %d reçu(s)\n", expected, actual);
}

static void print_comparison(const Expression *left, const char *comparison,
                             const Expression *right) {
    ast_print_expression(left, stderr);
    fprintf(stderr, " %s ", comparison);
    ast_print_expression(right, stderr);
}

void diagnostic_report_misplaced_not(SourcePosition position,
                                     const Expression *left,
                                     const char *comparison, const char *opposite,
                                     const Expression *right) {
    DiagnosticText text = diagnostic_texts[DIAG_MISPLACED_NOT];

    print_header(position, text.code);
    fprintf(stderr, "%s '", text.message);
    ast_print_expression(left, stderr);
    fputs("' : écris plutôt not (", stderr);
    print_comparison(left, comparison, right);
    fputs(") ou ", stderr);
    print_comparison(left, opposite, right);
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
