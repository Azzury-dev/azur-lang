// Rôle : regrouper tous les messages d'erreur du compilateur.
// Reçoit : le genre d'erreur, sa position et le texte concerné.
// Produit : un message en français sur stderr, ou du JSON sur stdout.
//
// Chaque message est d'abord écrit en mémoire, entre start_report et
// finish_report. Les fonctions diagnostic_report_... n'ont donc pas à savoir s'il
// sortira en texte ou en JSON.

// Rend visible open_memstream.
#define _POSIX_C_SOURCE 200809L

#include "diagnostic.h"

#include "ast.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
    // E0004 a servi pendant la v0 : ne pas le réutiliser.
    [DIAG_FLOAT_TOO_LARGE] = {"E0005", "nombre trop grand pour un float"},
    [DIAG_UNTERMINATED_STRING] = {"E0006", "texte non fermé avant la fin de la ligne"},
    [DIAG_UNKNOWN_ESCAPE] = {"E0007", "échappement inconnu (possibles : \\n \\t \\\" \\\\)"},
    [DIAG_INVALID_CHARACTER] = {"E0008", "caractère invalide dans un texte (UTF-8 attendu)"},
    // Ceux du parser sont suivis de « avant ... » : voir finish_syntax_report.
    [DIAG_EXPECTED_SYMBOL] = {"E0010", ""}, // Le message commence par le symbole.
    [DIAG_EXPECTED_NAME] = {"E0011", "nom attendu"},
    [DIAG_EXPECTED_TYPE] = {"E0012", "type attendu"},
    [DIAG_EXPECTED_EXPRESSION] = {"E0013", "expression attendue"},
    [DIAG_EXPECTED_STATEMENT] = {"E0014", "instruction attendue"},
    [DIAG_EXPECTED_ASSIGN_OR_CALL] = {"E0015", "'=' ou '(' attendu"},
    [DIAG_RETURN_NOT_LAST] = {"E0016", "fin de bloc attendue après 'return'"},
    [DIAG_MISSING_END] = {"E0017", "'end' attendu pour fermer"},
    [DIAG_EXPECTED_DECLARATION] = {"E0018", "'export', 'function', 'type', 'local' ou 'extern' attendu"},
    [DIAG_TOO_DEEP] = {"E0019", "code trop imbriqué ou expression trop longue, à découper"},
    [DIAG_BREAK_NOT_LAST] = {"E0020", "fin de bloc attendue après 'break'"},
    [DIAG_CALL_WITH_DOT] = {"E0021", "une méthode s'appelle avec ':', et ce nom n'est pas celui d'un module importé : ':' attendu"},
    [DIAG_EXPECTED_LIBRARY] = {"E0022", "nom de bibliothèque entre guillemets attendu"},
    [DIAG_LUA_FUNCTION] = {"E0023", "cette fonction de Lua n'existe pas en Azur"},
    [DIAG_WRONG_ARRAY_TYPE] = {"E0024", "un tableau s'écrit {T}, un dictionnaire {[string]: T} : type mal écrit"},
    [DIAG_PARAMETER_WITHOUT_TYPE] = {"E0025", "chaque paramètre a un type (nom: type) : ':' attendu"},
    [DIAG_FOR_IN] = {"E0026", "écris for i = début, fin do, ou for clé, valeur in pairs(d) do, ou for i, valeur in ipairs(t) do : '=' ou 'in' attendu"},
    [DIAG_ANONYMOUS_FUNCTION] = {"E0027", "une fonction n'est pas une valeur, déclare-la en haut du fichier : expression attendue"},
    [DIAG_PCALL_IN_EXPRESSION] = {"E0028", "pcall s'écrit seulement local ok, résultat, message = pcall(f, x) : expression attendue"},
    [DIAG_SEVERAL_VARIABLES] = {"E0029", "un local déclare une seule variable, sauf avec pcall (3 au plus) : 'pcall' attendu"},
    [DIAG_PCALL_ARGUMENTS] = {"E0030", "pcall reçoit le nom d'une fonction puis ses arguments, pcall(f, x) et non pcall(f(x)) : ',' ou ')' attendu"},
    [DIAG_MISPLACED_CONTRACT] = {"E0031", "requires et ensures se placent juste après la signature : instruction attendue"},
    [DIAG_IMPORT_NOT_FIRST] = {"E0032", "les imports se placent en haut du fichier : déclaration attendue"},
    [DIAG_WRONG_EXPORT] = {"E0033", "export s'applique à function, type ou extern : déclaration attendue"},
    [DIAG_EXPECTED_PATH] = {"E0034", "chemin entre guillemets attendu, comme import \"joueur\" as joueur,"},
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
    [DIAG_BREAK_OUTSIDE_LOOP] = {"E0121", "'break' en dehors d'une boucle"},
    [DIAG_COUNTER_ASSIGNED] = {"E0122", "la variable d'un for ne peut pas être modifiée"},
    [DIAG_WRONG_BOUND] = {"E0123", "mauvais type pour une borne ou le pas de"},
    [DIAG_DUPLICATE_TYPE] = {"E0124", "type déjà défini"},
    [DIAG_REDEFINED_TYPE] = {"E0125", "type fourni par Azur, impossible à redéfinir"},
    [DIAG_DUPLICATE_FIELD] = {"E0126", "champ déjà écrit dans cette table"},
    [DIAG_UNKNOWN_FIELD] = {"E0127", "champ inconnu"},
    [DIAG_MISSING_FIELD] = {"E0128", "valeur absente pour le champ"},
    [DIAG_UNNAMED_FIELD] = {"E0129", "nom de champ attendu (champ = valeur) pour une table de type"},
    [DIAG_TABLE_WITHOUT_TYPE] = {"E0130", "type à préciser pour cette table (local t: Nom = {...}, local t: {int} = {} ou local t: {[string]: int} = {})"},
    [DIAG_UNEXPECTED_TABLE] = {"E0131", "table donnée à la place d'une valeur de type"},
    [DIAG_WRONG_FIELD_VALUE] = {"E0132", "mauvais type pour le champ"},
    [DIAG_WRONG_FIELD_OWNER] = {"E0133", "valeur sans champs, impossible d'y trouver"},
    [DIAG_DOUBLE_OPTIONAL] = {"E0134", "un seul '?' est permis dans"},
    [DIAG_NIL_WITHOUT_TYPE] = {"E0135", "type à préciser (local x: T? = nil) pour la variable"},
    [DIAG_ARRAY_OF_OPTIONAL] = {"E0136", "un tableau ne peut pas contenir nil"},
    [DIAG_NAMED_ELEMENT] = {"E0137", "un tableau n'a pas de champs, seulement des valeurs"},
    [DIAG_WRONG_ELEMENT] = {"E0138", "mauvais type pour une valeur de"},
    [DIAG_WRONG_INDEXED] = {"E0139", "cette valeur n'a pas de cases à lire avec"},
    [DIAG_WRONG_INDEX] = {"E0140", "mauvais type pour l'indice après"},
    [DIAG_WRONG_SELF] = {"E0141", "le premier paramètre d'une méthode doit être self, du type écrit avant le point"},
    [DIAG_METHOD_IS_FIELD] = {"E0142", "ce type a déjà un champ de ce nom"},
    [DIAG_UNKNOWN_METHOD] = {"E0143", "méthode inconnue pour ce type"},
    [DIAG_WRONG_RECEIVER] = {"E0144", "mauvais type pour appeler la méthode"},
    [DIAG_C_TYPE_OUTSIDE] = {"E0145", "type réservé aux fonctions extern"},
    [DIAG_NOT_A_C_TYPE] = {"E0146", "type impossible dans une fonction extern (possibles : c_int c_string int float bool)"},
    [DIAG_WRONG_LIBRARY] = {"E0147", "nom de bibliothèque impossible (lettres, chiffres, _ - . +)"},
    [DIAG_OPTIONAL_RECEIVER] = {"E0148", "impossible d'ajouter une méthode à un type avec '?'"},
    [DIAG_RESERVED_EXTERN] = {"E0149", "nom réservé à Azur, impossible pour une fonction extern"},
    [DIAG_CALL_IN_GLOBAL] = {"E0150", "un local en haut d'un fichier ne peut pas appeler une fonction de ce fichier"},
    [DIAG_PROVIDED_METHOD] = {"E0151", "ce type a déjà cette méthode, fournie par Azur ou par un module importé"},
    [DIAG_GLOBAL_TOO_EARLY] = {"E0152", "ce local de fichier n'a pas encore de valeur ici, déclare-le plus haut"},
    [DIAG_PCALL_FUNCTION] = {"E0153", "pcall demande une fonction écrite en Azur"},
    [DIAG_PCALL_NO_RESULT] = {"E0154", "cette fonction ne renvoie rien, écris local ok, message = pcall(...)"},
    [DIAG_PCALL_OUTSIDE] = {"E0155", "pcall est possible seulement dans une fonction"},
    [DIAG_IMPORT_NOT_FOUND] = {"E0156", "module introuvable (chemin sans .azr, à partir du dossier de ce fichier)"},
    [DIAG_IMPORT_CYCLE] = {"E0157", "deux modules ne peuvent pas s'importer l'un l'autre, même par un troisième"},
    [DIAG_DUPLICATE_IMPORT] = {"E0158", "un autre module a déjà ce nom"},
    [DIAG_NAME_OF_MODULE] = {"E0159", "ce nom est déjà celui d'un module importé"},
    [DIAG_PRIVATE] = {"E0160", "privé dans son fichier, à déclarer avec export"},
    [DIAG_UNKNOWN_IN_MODULE] = {"E0161", "absent de ce module"},
    [DIAG_METHOD_CONFLICT] = {"E0162", "deux modules importés ajoutent la même méthode au même type"},
    [DIAG_DIFFERENT_EXTERN] = {"E0163", "un autre fichier déclare cette fonction C avec d'autres types"},
    [DIAG_WRONG_KEY_TYPE] = {"E0164", "une clé de dictionnaire est un string ou un int"},
    [DIAG_DICTIONARY_OF_OPTIONAL] = {"E0165", "un dictionnaire ne peut pas contenir nil : une clé absente donne déjà nil"},
    [DIAG_WRONG_KEY] = {"E0166", "mauvais type pour une clé de"},
    [DIAG_ENTRY_WITHOUT_KEY] = {"E0167", "clé absente, écris [clé] = valeur ou nom = valeur dans"},
    [DIAG_WRONG_PAIRS] = {"E0168", "mauvais type pour"},
    [DIAG_WRONG_WEAK] = {"E0169", "weak demande une struct qui peut devenir nil, comme weak parent: Noeud?, pour le champ"},
    [DIAG_UNKNOWN_ANY] = {"E0170", "de quel type est cet any ? Range-le d'abord dans une variable typée, comme local n: int = x, avant"},
    [DIAG_OPTIONAL_ANY] = {"E0171", "un any peut déjà valoir nil, écris any sans ?"},
    [DIAG_DICTIONARY_FIELD] = {"E0172", "un dictionnaire se lit avec des crochets, écris d[\"nom\"] et non d.nom"},
    [DIAG_USAGE] = {"E0901", "utilisation : azur COMMANDE fichier.azr\n"
                   "  build   crée l'exécutable (--release à la fin : optimise, sans les contrats)\n"
                   "  run     compile puis lance (la suite est donnée au programme)\n"
                   "  check   vérifie sans compiler (--json à la fin : erreurs en JSON)\n"
                   "  fmt     met le fichier en forme, sans changer le programme\n"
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

// --- Habitudes de Lua ---

typedef struct {
    const char *name;
    const char *azur;
} LuaHint;

// Ce que quelqu'un qui connaît Lua ou Luau écrit par habitude, et son équivalent. Tirés
// de vrais essais avec des IA : voir docs/test-ia.md.
static const LuaHint lua_hints[] = {
    {"io.read", "read_line()"},
    {"io", "read_line()"},
    {"io.write", "print(x)"},
    {"input", "read_line()"},
    {"tostring", "string(x)"},
    {"tonumber", "s:to_int() ou s:to_float()"},
    {"number", "int ou float"},
    {"boolean", "bool"},
    {"table", "{T}, {[string]: T}, ou type Nom = { champ: T }"},
    {"dict", "{[string]: T}"},
    {"map", "{[string]: T}"},
    {"pairs", "for cle, valeur in pairs(d) do"},
    {"ipairs", "for i, valeur in ipairs(t) do"},
    {"list", "{T}"},
    {"array", "{T}"},
    {"insert", "t[#t + 1] = valeur"},
    {"table.insert", "t[#t + 1] = valeur"},
    {"remove", "t[#t] = nil"},
    {"table.remove", "t[#t] = nil"},
    {"table.concat", "textes:join(séparateur)"},
    {"concat", "textes:join(séparateur)"},
    {"len", "#s"},
    {"string.len", "#s"},
    {"string.sub", "s:sub(i, j)"},
    {"string.find", "s:find(texte)"},
    {"string.byte", "s:byte(i)"},
    {"string.split", "s:split(séparateur)"},
    {"split", "s:split(séparateur)"},
    {"math.floor", "int(x), qui coupe vers zéro, ou a // b"},
    {"math.sqrt", "extern \"m\" function sqrt(x: float): float"},
    {"assert", "requires après la signature, ou if et error(message)"},
    {"require", "import \"fichier\" as nom, en haut du fichier"},
    {"os.exit", "return dans main, ou error(message)"},
};

// NULL si ce nom n'est pas connu.
static const char *find_lua_hint(SourceText name) {
    for (size_t i = 0; i < sizeof(lua_hints) / sizeof(lua_hints[0]); i++) {
        if (strlen(lua_hints[i].name) == name.length &&
            memcmp(lua_hints[i].name, name.start, name.length) == 0) {
            return lua_hints[i].azur;
        }
    }
    return NULL;
}

// --- JSON ---

static void print_json_text(SourceText text) {
    putchar('"');
    while (text.length > 0) {
        unsigned char c = (unsigned char)text.start[0];
        size_t length = utf8_length(text);

        if (length == 0) {
            // JSON doit être en UTF-8 valide : caractère de remplacement.
            fputs("\\ufffd", stdout);
            length = 1;
        } else if (c == '"' || c == '\\') {
            printf("\\%c", c);
        } else if (c < 0x20) {
            printf("\\u%04x", c);
        } else {
            fwrite(text.start, 1, length, stdout);
        }
        text.start += length;
        text.length -= length;
    }
    putchar('"');
}

static SourceText text_of(const char *string) {
    return (SourceText){string, strlen(string)};
}

static void print_json_error(SourcePosition position, const char *code,
                             SourceText message, SourceText suggestion) {
    // Une virgule sépare cette erreur de la précédente.
    fputs(position.diagnostics->count > 0 ? ",\n  {" : "\n  {", stdout);
    printf("\"code\": \"%s\", \"message\": ", code);
    print_json_text(message);
    fputs(", \"file\": ", stdout);
    print_json_text(text_of(position.diagnostics->file));
    printf(", \"line\": %d, \"column\": %d", position.line, position.column);
    if (suggestion.length > 0) {
        fputs(", \"suggestion\": ", stdout);
        print_json_text(suggestion);
    }
    putchar('}');
}

void diagnostics_begin(const Diagnostics *diagnostics) {
    if (diagnostics->json) {
        putchar('[');
    }
}

void diagnostics_end(const Diagnostics *diagnostics) {
    if (diagnostics->json) {
        fputs(diagnostics->count > 0 ? "\n]\n" : "]\n", stdout);
    }
}

// --- Écriture d'un message ---

typedef struct {
    SourcePosition position;
    const char *code;
    FILE *stream; // Où écrire le message.
    char *buffer; // Son texte, tenu à jour par stream.
    size_t length;
} Report;

static void start_report(Report *report, SourcePosition position, DiagnosticKind kind) {
    report->position = position;
    report->code = diagnostic_texts[kind].code;
    report->stream = open_memstream(&report->buffer, &report->length);
    if (report->stream == NULL) {
        diagnostic_report_tool(DIAG_OUT_OF_MEMORY, NULL);
        exit(EXIT_FAILURE);
    }
    fputs(diagnostic_texts[kind].message, report->stream);
}

// Termine le texte du message. buffer peut changer d'adresse ici : ne garder
// aucun pointeur dedans avant cet appel.
static void close_message(Report *report) {
    if (report->stream != NULL) {
        fclose(report->stream);
        report->stream = NULL;
    }
}

// suggestion est le texte de remplacement donné en JSON, ou un texte vide.
// Un message peut citer un texte du source, avec des caractères de contrôle qui
// changeraient l'affichage du terminal.
static void print_visible(const char *text, size_t length) {
    for (size_t i = 0; i < length; i++) {
        unsigned char c = (unsigned char)text[i];
        fputc(c < 0x20 || c == 0x7F ? '?' : c, stderr);
    }
}

static void finish_report(Report *report, SourceText suggestion) {
    SourcePosition position = report->position;
    close_message(report);

    if (position.diagnostics->json) {
        SourceText message = {report->buffer, report->length};
        print_json_error(position, report->code, message, suggestion);
    } else {
        fprintf(stderr, "%s:%d:%d: erreur %s : ", position.diagnostics->file,
                position.line, position.column, report->code);
        print_visible(report->buffer, report->length);
        fputc('\n', stderr);
    }
    free(report->buffer);
    position.diagnostics->count++;
}

static void print_quoted(FILE *stream, SourceText text) {
    unsigned char first = (unsigned char)text.start[0];

    // Un caractère de contrôle serait invisible ou abîmerait le terminal.
    if (first < 0x20 || first == 0x7F) {
        fprintf(stream, "octet 0x%02X", first);
        return;
    }
    fputc('\'', stream);
    fwrite(text.start, 1, text.length, stream);
    fputc('\'', stream);
}

// Fin commune aux messages du parser.
static void finish_syntax_report(Report *report, SourceText found) {
    fputs(" avant ", report->stream);
    if (found.length == 0) {
        fputs("la fin du fichier", report->stream);
    } else {
        print_quoted(report->stream, found);
    }
    finish_report(report, (SourceText){0});
}

// --- Erreurs ---

void diagnostic_report_source(SourcePosition position, DiagnosticKind kind,
                              SourceText detail) {
    Report report;
    start_report(&report, position, kind);
    fputs(" : ", report.stream);
    print_quoted(report.stream, detail);
    finish_report(&report, (SourceText){0});
}

void diagnostic_report_syntax(SourcePosition position, DiagnosticKind kind,
                              SourceText found) {
    Report report;
    start_report(&report, position, kind);
    finish_syntax_report(&report, found);
}

void diagnostic_report_missing_symbol(SourcePosition position, const char *expected,
                                      SourceText found) {
    Report report;
    start_report(&report, position, DIAG_EXPECTED_SYMBOL);
    fprintf(report.stream, "'%s' attendu", expected);
    finish_syntax_report(&report, found);
}

void diagnostic_report_missing_end(SourcePosition position,
                                   const char *opener, int opener_line,
                                   SourceText found) {
    Report report;
    start_report(&report, position, DIAG_MISSING_END);
    fprintf(report.stream, " '%s' (ligne %d)", opener, opener_line);
    finish_syntax_report(&report, found);
}

void diagnostic_report_too_deep(SourcePosition position, int maximum) {
    Report report;
    start_report(&report, position, DIAG_TOO_DEEP);
    fprintf(report.stream, " (maximum %d niveaux)", maximum);
    finish_report(&report, (SourceText){0});
}

void diagnostic_report_unknown(SourcePosition position, DiagnosticKind kind,
                               SourceText name, SourceText suggestion) {
    Report report;
    start_report(&report, position, kind);
    fputs(" : ", report.stream);
    print_quoted(report.stream, name);
    const char *hint = find_lua_hint(name);
    if (hint != NULL) {
        fprintf(report.stream, " (en Azur : %s)", hint);
        suggestion = (SourceText){0}; // Un nom proche serait moins utile.
    }
    // En JSON, la suggestion a son propre champ.
    if (suggestion.length > 0 && !position.diagnostics->json) {
        fputs(", essaie ", report.stream);
        print_quoted(report.stream, suggestion);
    }
    finish_report(&report, suggestion);
}

void diagnostic_report_duplicate(SourcePosition position, DiagnosticKind kind,
                                 SourceText name, int first_line) {
    Report report;
    start_report(&report, position, kind);
    fputs(" : ", report.stream);
    print_quoted(report.stream, name);
    fprintf(report.stream, " (ligne %d)", first_line);
    finish_report(&report, (SourceText){0});
}

void diagnostic_report_type(SourcePosition position, DiagnosticKind kind,
                            SourceText subject,
                            const char *expected, const char *actual) {
    Report report;
    start_report(&report, position, kind);
    fputc(' ', report.stream);
    print_quoted(report.stream, subject);
    fprintf(report.stream, " : %s attendu, %s reçu", expected, actual);
    size_t length = strlen(expected);
    if (strcmp(actual, expected) == 0) {
        fputs(" (deux types différents du même nom, déclarés dans deux fichiers)", report.stream);
    } else if (strncmp(actual, expected, length) == 0 &&
               strcmp(actual + length, "?") == 0) {
        fputs(" (à tester avant avec ~= nil, dans une variable)", report.stream);
    } else if (strcmp(expected, "any") == 0) {
        fputs(" (un any contient int, float, bool, string, nil ou une table {...} écrite sur place)",
              report.stream);
    } else if (kind == DIAG_WRONG_OPERAND &&
               (subject.start[0] == 'o' || subject.start[0] == 'a')) { // or, and
        fputs(" (pour une valeur par défaut, utilise if)", report.stream);
    } else if (kind == DIAG_WRONG_ARGUMENT && strcmp(actual, "string") == 0 &&
               (strcmp(expected, "int") == 0 || strcmp(expected, "float") == 0)) {
        fputs(" (pour convertir : s:to_int() ou s:to_float())", report.stream);
    }
    finish_report(&report, (SourceText){0});
}

void diagnostic_report_argument_count(SourcePosition position, SourceText function,
                                      int minimum, int maximum, int actual) {
    Report report;
    start_report(&report, position, DIAG_ARGUMENT_COUNT);
    fputc(' ', report.stream);
    print_quoted(report.stream, function);
    if (minimum < maximum) {
        fprintf(report.stream, " : %d à %d attendus, %d reçu(s)", minimum, maximum, actual);
    } else {
        fprintf(report.stream, " : %d attendu(s), %d reçu(s)", maximum, actual);
    }
    finish_report(&report, (SourceText){0});
}

static void print_comparison(FILE *stream, const Expression *left,
                             const char *comparison, const Expression *right) {
    ast_print_expression(left, stream);
    fprintf(stream, " %s ", comparison);
    ast_print_expression(right, stream);
}

void diagnostic_report_misplaced_not(SourcePosition position,
                                     const Expression *left,
                                     const char *comparison, const char *opposite,
                                     const Expression *right) {
    Report report;
    start_report(&report, position, DIAG_MISPLACED_NOT);
    fputs(" '", report.stream);
    ast_print_expression(left, report.stream);
    fputs("' : écris plutôt ", report.stream);

    // La première correction sert aussi de suggestion en JSON. fflush met à jour
    // report.length, qui donne sa position dans le message.
    fflush(report.stream);
    size_t start = report.length;
    fputs("not (", report.stream);
    print_comparison(report.stream, left, comparison, right);
    fputc(')', report.stream);
    fflush(report.stream);
    size_t end = report.length;

    if (opposite != NULL) {
        fputs(" ou ", report.stream);
        print_comparison(report.stream, left, opposite, right);
    }
    close_message(&report);
    finish_report(&report, (SourceText){report.buffer + start, end - start});
}

void diagnostic_report_unreadable_file(Diagnostics *diagnostics) {
    if (!diagnostics->json) {
        diagnostic_report_tool(DIAG_CANNOT_READ_FILE, diagnostics->file);
        diagnostics->count++;
        return;
    }
    // Ligne et colonne 0 : l'erreur n'est à aucun endroit du fichier.
    Report report;
    start_report(&report, (SourcePosition){diagnostics, 0, 0}, DIAG_CANNOT_READ_FILE);
    finish_report(&report, (SourceText){0});
}

void diagnostic_report_tool(DiagnosticKind kind, const char *detail) {
    DiagnosticText text = diagnostic_texts[kind];

    fprintf(stderr, "azur: erreur %s : %s", text.code, text.message);
    if (detail != NULL) {
        fprintf(stderr, " : %s", detail);
    }
    fputc('\n', stderr);
}
