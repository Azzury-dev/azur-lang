// Rôle : charger tous les fichiers d'un programme.
// Reçoit : le chemin du fichier principal et celui du prélude.
// Produit : un Program dont chaque Module est lu, dans l'ordre où il faut les traiter.
//
// Chaque import d'un fichier est chargé juste avant lui dans la liste, avec la même
// fonction. Un fichier importé à plusieurs endroits n'est lu qu'une fois.

// Rend visible stat.
#define _POSIX_C_SOURCE 200809L

#include "modules.h"

#include "memory.h"
#include "parser.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

// --- Lecture du source ---

typedef struct {
    char *text;
    size_t length;
} Source;

// Lit le flux jusqu'au bout en agrandissant le tampon au besoin : demander la
// taille à l'avance ne marche pas avec tous les fichiers (dossier, tube).
// Renvoie false si la lecture échoue.
static bool read_stream(FILE *stream, Source *source) {
    size_t capacity = 4096;
    source->length = 0;
    source->text = malloc(capacity);

    while (source->text != NULL) {
        source->length += fread(source->text + source->length, 1,
                                capacity - source->length, stream);
        if (ferror(stream)) {
            free(source->text);
            return false;
        }
        if (source->length < capacity) {
            source->text[source->length] = '\0'; // Exigé par le lexer.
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
    exit(EXIT_FAILURE);
}

// En cas de succès, l'appelant doit libérer source->text.
static bool read_file(const char *path, Source *source) {
    FILE *stream = fopen(path, "rb");
    if (stream == NULL) {
        return false;
    }
    bool success = read_stream(stream, source);
    fclose(stream);
    return success;
}

// --- Imports ---

// Chemin du fichier importé : celui qui est écrit, à partir du dossier de importer, avec
// .azr à la fin. L'appelant doit libérer le résultat.
static char *import_path(const Module *importer, const Import *import) {
    const char *slash = strrchr(importer->file, '/');
    size_t directory = slash != NULL ? (size_t)(slash - importer->file) + 1 : 0;
    char *path = allocate(directory + import->path.length + strlen(".azr") + 1);

    char *name = path + directory;
    size_t length = decode_string(import->path, name);
    // Un chemin complet, comme "/home/bob/outils", ne part pas du dossier.
    if (length > 0 && name[0] == '/') {
        memmove(path, name, length);
        name = path;
    } else {
        memcpy(path, importer->file, directory);
    }
    strcpy(name + length, ".azr");
    return path;
}

// Le même fichier peut s'écrire de plusieurs façons : a, ./a, ../dossier/a.
static bool is_same_file(const char *first, const char *second) {
    struct stat first_status;
    struct stat second_status;
    return stat(first, &first_status) == 0 && stat(second, &second_status) == 0 &&
           first_status.st_dev == second_status.st_dev &&
           first_status.st_ino == second_status.st_ino;
}

static Module *find_module(const Program *program, const char *path) {
    for (Module *module = program->modules; module != NULL; module = module->next) {
        if (is_same_file(module->file, path)) {
            return module;
        }
    }
    return NULL;
}

static bool load_imports(Diagnostics *diagnostics, Program *program, Module *module);

// Lit module, qui contient son source, puis tout ce qu'il importe.
static bool parse_module(Diagnostics *diagnostics, Program *program, Module *module) {
    diagnostics->file = module->file;
    module->is_loading = true;
    bool success = parser_parse(diagnostics, module, &program->types) &&
                   load_imports(diagnostics, program, module);
    module->is_loading = false;
    return success;
}

static bool load_import(Diagnostics *diagnostics, Program *program, Module *importer,
                        Import *import) {
    diagnostics->file = importer->file; // Un autre import a pu le changer.
    SourcePosition position = {diagnostics, import->path.line, import->path.column};
    char *path = import_path(importer, import);
    import->module = find_module(program, path);
    if (import->module != NULL) {
        free(path);
        if (import->module->is_loading) {
            diagnostic_report_source(position, DIAG_IMPORT_CYCLE, token_text(import->path));
            return false;
        }
        return true;
    }

    Source source;
    if (!read_file(path, &source)) {
        free(path);
        diagnostic_report_source(position, DIAG_IMPORT_NOT_FOUND, token_text(import->path));
        return false;
    }
    import->module = ast_new_module(program, path, source.text, importer);
    import->module->length = source.length;
    return parse_module(diagnostics, program, import->module);
}

static bool load_imports(Diagnostics *diagnostics, Program *program, Module *module) {
    for (Import *import = module->imports; import != NULL; import = import->next) {
        if (!load_import(diagnostics, program, module, import)) {
            return false;
        }
    }
    return true;
}

// Ajoute à la fin du programme un fichier que personne n'importe, sans analyser son
// texte. Renvoie NULL s'il est illisible.
static Module *add_file(Diagnostics *diagnostics, Program *program, const char *path) {
    diagnostics->file = path;
    Source source;
    if (!read_file(path, &source)) {
        diagnostic_report_unreadable_file(diagnostics);
        return NULL;
    }
    char *copy = allocate(strlen(path) + 1); // Le module libérera la sienne.
    strcpy(copy, path);
    Module *module = ast_new_module(program, copy, source.text, NULL);
    module->length = source.length;
    return module;
}

static bool load_file(Diagnostics *diagnostics, Program *program, const char *path,
                      bool is_prelude) {
    Module *module = add_file(diagnostics, program, path);
    if (module == NULL) {
        return false;
    }
    module->is_prelude = is_prelude;
    return parse_module(diagnostics, program, module);
}

bool modules_load(Diagnostics *diagnostics, Program *program, const char *prelude_path,
                  const char *main_path) {
    return load_file(diagnostics, program, prelude_path, true) &&
           load_file(diagnostics, program, main_path, false);
}

bool modules_load_alone(Diagnostics *diagnostics, Program *program, const char *path) {
    Module *module = add_file(diagnostics, program, path);
    return module != NULL && parser_parse(diagnostics, module, &program->types);
}
