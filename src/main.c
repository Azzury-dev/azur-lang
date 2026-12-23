// Rôle : point d'entrée du compilateur, enchaîne les étapes.
// Reçoit : le chemin d'un fichier .azr en argument.
// Produit : pour l'instant, la liste des jetons sur stdout.
//           Code de sortie 0 si tout va bien, 1 en cas d'erreur.

#include "diagnostic.h"
#include "lexer.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct {
    char *text;
    size_t length;
} Source;

// Lit le flux jusqu'au bout en agrandissant le tampon au besoin : demander la
// taille à l'avance ne marche pas avec tous les fichiers (dossier, tube).
static bool read_stream(FILE *stream, const char *path, Source *source) {
    size_t capacity = 4096;
    source->length = 0;
    source->text = malloc(capacity);

    while (source->text != NULL) {
        source->length += fread(source->text + source->length, 1,
                                capacity - source->length, stream);
        if (ferror(stream)) {
            diagnostic_report_tool(DIAG_CANNOT_READ_FILE, path);
            free(source->text);
            return false;
        }
        if (source->length < capacity) {
            return true;
        }

        capacity *= 2;
        char *larger = realloc(source->text, capacity);
        if (larger == NULL) {
            free(source->text);
        }
        source->text = larger;
    }
    diagnostic_report_tool(DIAG_OUT_OF_MEMORY, NULL);
    return false;
}

// En cas de succès, l'appelant doit libérer source->text.
static bool read_file(const char *path, Source *source) {
    FILE *stream = fopen(path, "rb");
    if (stream == NULL) {
        diagnostic_report_tool(DIAG_CANNOT_READ_FILE, path);
        return false;
    }
    bool success = read_stream(stream, path, source);
    fclose(stream);
    return success;
}

// Provisoire : sera remplacé par l'appel au parser à l'étape 2.
static bool print_tokens(const char *path, const Source *source) {
    Lexer lexer = lexer_create(source->text, source->length);
    bool success = true;

    for (;;) {
        Token token = lexer_next(&lexer);

        if (token.kind == TOKEN_ERROR) {
            diagnostic_report_source(path, token.line, token.column, token.error,
                                     token.start, token.length);
            success = false;
            continue;
        }
        printf("%d:%d\t%s\t%.*s\n", token.line, token.column,
               token_kind_name(token.kind), (int)token.length, token.start);
        if (token.kind == TOKEN_END_OF_FILE) {
            return success;
        }
    }
}

int main(int argc, char **argv) {
    if (argc != 2) {
        diagnostic_report_tool(DIAG_USAGE, NULL);
        return EXIT_FAILURE;
    }

    Source source;
    if (!read_file(argv[1], &source)) {
        return EXIT_FAILURE;
    }
    bool success = print_tokens(argv[1], &source);
    free(source.text);
    return success ? EXIT_SUCCESS : EXIT_FAILURE;
}
