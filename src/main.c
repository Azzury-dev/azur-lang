// Rôle : point d'entrée du compilateur, enchaîne les étapes.
// Reçoit : le chemin d'un fichier .azr, précédé ou non de --tree.
// Produit : pour l'instant, vérifie le programme. --tree affiche l'arbre.
//           Code de sortie 0 si tout va bien, 1 en cas d'erreur.

#include "checker.h"
#include "diagnostic.h"
#include "parser.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

// Provisoire : le générateur s'ajoutera après le vérificateur.
static bool compile(const char *path, const Source *source, bool show_tree) {
    Program program;
    if (!parser_parse(path, source->text, source->length, &program)) {
        return false;
    }

    bool success = true;
    if (show_tree) {
        // Sans vérifier : l'arbre sert justement à comprendre une erreur.
        ast_print_program(&program, stdout);
    } else {
        success = checker_check(path, &program);
    }
    ast_free_program(&program);
    return success;
}

int main(int argc, char **argv) {
    bool show_tree = argc == 3 && strcmp(argv[1], "--tree") == 0;
    if (argc != 2 && !show_tree) {
        diagnostic_report_tool(DIAG_USAGE, NULL);
        return EXIT_FAILURE;
    }

    const char *path = argv[argc - 1];
    Source source;
    if (!read_file(path, &source)) {
        return EXIT_FAILURE;
    }
    bool success = compile(path, &source, show_tree);
    free(source.text);
    return success ? EXIT_SUCCESS : EXIT_FAILURE;
}
