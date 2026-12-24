// Role: load all the files of a program.
// Receives: the path of the main file and that of the library.
// Produces: a Program where each Module is read, in the order they must be processed.
//
// Each import of a file is loaded just before it in the list, with the same
// function. A file imported in several places is read only once.

// Makes stat visible.
#define _POSIX_C_SOURCE 200809L

#include "modules.h"

#include "memory.h"
#include "parser.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

// --- Reading the source ---

typedef struct {
    char *text;
    size_t length;
} Source;

// Reads the stream to the end, growing the buffer as needed: asking for the
// size in advance does not work with every file (directory, pipe).
// Returns false if the reading fails.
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
            source->text[source->length] = '\0'; // Required by the lexer.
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

// On success, the caller must free source->text.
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

#define LIBRARY_PREFIX "std/"

static bool is_library_import(const Import *import) {
    size_t length = strlen(LIBRARY_PREFIX);
    return import->path.length > length + 2 && // The two quotes.
           memcmp(import->path.start + 1, LIBRARY_PREFIX, length) == 0;
}

// Path of the imported file: the one that is written, with .azr at the end. It starts from the
// folder of the importer, or from the library for std/. The caller must free the result.
static char *import_path(const Program *program, const Module *importer,
                         const Import *import) {
    const char *slash = strrchr(importer->file, '/');
    const char *start = importer->file;
    size_t directory = slash != NULL ? (size_t)(slash - importer->file) + 1 : 0;
    if (is_library_import(import)) {
        start = program->library;
        directory = strlen(program->library);
    }
    char *path = allocate(directory + import->path.length + strlen(".azr") + 1);

    char *name = path + directory;
    size_t length = decode_string(import->path, name);
    // A full path, like "/home/bob/tools", does not start from the directory.
    if (length > 0 && name[0] == '/') {
        memmove(path, name, length);
        name = path;
    } else {
        memcpy(path, start, directory);
    }
    strcpy(name + length, ".azr");
    return path;
}

// The same file can be written in several ways: a, ./a, ../folder/a.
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

// Reads module, which holds its source, then everything it imports.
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
    diagnostics->file = importer->file; // Another import may have changed it.
    SourcePosition position = {diagnostics, import->path.line, import->path.column};
    char *path = import_path(program, importer, import);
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
    import->module->is_library = is_library_import(import);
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

// Adds at the end of the program a file that nobody imports, without analyzing its
// text. Returns NULL if it is unreadable.
static Module *add_file(Diagnostics *diagnostics, Program *program, const char *path) {
    diagnostics->file = path;
    Source source;
    if (!read_file(path, &source)) {
        diagnostic_report_unreadable_file(diagnostics);
        return NULL;
    }
    char *copy = allocate(strlen(path) + 1); // The module will free its own.
    strcpy(copy, path);
    Module *module = ast_new_module(program, copy, source.text, NULL);
    module->length = source.length;
    return module;
}

static bool load_prelude(Diagnostics *diagnostics, Program *program) {
    const char *name = "prelude.azr";
    char *path = allocate(strlen(program->library) + strlen(name) + 1);
    strcpy(path, program->library);
    strcat(path, name);
    Module *module = add_file(diagnostics, program, path);
    free(path);
    if (module == NULL) {
        return false;
    }
    module->is_prelude = true;
    module->is_library = true;
    return parse_module(diagnostics, program, module);
}

bool modules_load(Diagnostics *diagnostics, Program *program, const char *library,
                  const char *main_path) {
    program->library = library;
    if (!load_prelude(diagnostics, program)) {
        return false;
    }
    Module *module = add_file(diagnostics, program, main_path);
    return module != NULL && parse_module(diagnostics, program, module);
}

bool modules_load_alone(Diagnostics *diagnostics, Program *program, const char *path) {
    Module *module = add_file(diagnostics, program, path);
    return module != NULL && parser_parse(diagnostics, module, &program->types);
}
