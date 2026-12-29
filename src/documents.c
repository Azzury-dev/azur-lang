// Role: hold the files open in the editor, and what the compiler understands of them, for
//       azur lsp.
// Receives: the texts sent by the editor, saved or not.
// Produces: an Analysis: the checked tree of a file and of everything it imports.
//
// Each analysis starts from nothing and keeps its own copy of the texts: it is fast enough, and
// nothing can be out of date.

#include "documents.h"

#include "checker.h"
#include "files.h"
#include "locations.h"
#include "memory.h"
#include "modules.h"
#include "system.h"

#include <stdlib.h>
#include <string.h>

// --- Texts ---

static char *copy_text(const char *text, size_t length) {
    char *copy = allocate(length + 1); // Filled with zeros.
    memcpy(copy, text, length);
    return copy;
}

char *documents_read(const Documents *documents, const Replacement *replacements,
                     const char *path, size_t *length) {
    char *real = find_real_path(path);
    while (replacements != NULL && strcmp(replacements->path, real) != 0) {
        replacements = replacements->next;
    }
    const Document *document = documents_find_path(documents, real);
    // A link of a downloaded project can lead to a device, which never ends.
    bool is_file = system_is_file(real);
    free(real);
    if (replacements != NULL) {
        *length = replacements->length;
        return copy_text(replacements->text, replacements->length);
    }
    if (document != NULL) {
        *length = document->length;
        return copy_text(document->text, document->length);
    }
    return is_file ? read_file(path, length) : NULL;
}

// --- Analysis ---

typedef struct {
    const Documents *documents;
    const Replacement *replacements;
} ReadContext;

static char *read_for_analysis(void *context, const char *path, size_t *length) {
    const ReadContext *read = context;
    return documents_read(read->documents, read->replacements, path, length);
}

Analysis *analysis_create(const Documents *documents, const Replacement *replacements,
                          const char *path, bool has_cursor, size_t cursor) {
    Analysis *analysis = allocate(sizeof(Analysis));
    Program *program = &analysis->program;
    ReadContext context = {documents, replacements};
    program->editor.is_tolerant = true;
    program->editor.read = read_for_analysis;
    program->editor.read_context = &context;
    analysis->errors.is_kept = true;
    modules_load(&analysis->errors, program, documents->library, path);

    const Module *module = program->modules != NULL ? ast_main_module(program) : NULL;
    if (module != NULL && !module->is_prelude) {
        analysis->module = module;
        program->editor.cursor = has_cursor ? module->source + cursor : NULL;
        checker_check(&analysis->errors, program, false);
    }
    program->editor.read = NULL; // context disappears here.
    program->editor.read_context = NULL;
    return analysis;
}

void analysis_free(Analysis *analysis) {
    if (analysis != NULL) {
        diagnostics_free(&analysis->errors);
        ast_free_program(&analysis->program);
        free(analysis);
    }
}

const Module *find_module_of(const Program *program, const char *text) {
    for (const Module *module = program->modules; module != NULL; module = module->next) {
        if (text >= module->source && text <= module->source + module->length) {
            return module;
        }
    }
    return NULL;
}

// --- Documents ---

Document *documents_find(const Documents *documents, const char *uri) {
    Document *document = documents->first;
    while (document != NULL && strcmp(document->uri, uri) != 0) {
        document = document->next;
    }
    return document;
}

const Document *documents_find_path(const Documents *documents, const char *path) {
    const Document *document = documents->first;
    while (document != NULL && strcmp(document->path, path) != 0) {
        document = document->next;
    }
    return document;
}

char *documents_uri_of(const Documents *documents, const char *path) {
    const Document *document = documents_find_path(documents, path);
    return document != NULL ? format_text("%s", document->uri) : uri_from_path(path);
}

bool documents_is_library(const Documents *documents, const char *path) {
    const char *const parts[] = {"prelude.azr", "std"};
    bool is_found = false;
    for (size_t i = 0; i < sizeof(parts) / sizeof(parts[0]); i++) {
        char *name = format_text("%s%s", documents->library, parts[i]);
        char *part = find_real_path(name);
        size_t length = strlen(part);
        is_found = is_found || (strncmp(path, part, length) == 0 &&
                                (path[length] == '\0' || path[length] == '/'));
        free(part);
        free(name);
    }
    return is_found;
}

void documents_analyze(const Documents *documents, Document *document) {
    analysis_free(document->analysis);
    document->analysis = analysis_create(documents, NULL, document->path, false, 0);
}

Document *documents_set(Documents *documents, const char *uri, const char *text,
                        size_t length) {
    Document *document = documents_find(documents, uri);
    if (document == NULL) {
        document = allocate(sizeof(Document));
        document->uri = format_text("%s", uri);
        char *path = path_from_uri(uri);
        document->path = find_real_path(path);
        free(path);
        document->next = documents->first;
        documents->first = document;
    }
    free(document->text);
    document->text = copy_text(text, length);
    document->length = length;
    documents_analyze(documents, document);
    return document;
}

void documents_close(Documents *documents, Document *document) {
    Document **slot = &documents->first;
    while (*slot != document) {
        slot = &(*slot)->next;
    }
    *slot = document->next;
    analysis_free(document->analysis);
    free(document->uri);
    free(document->path);
    free(document->text);
    free(document);
}

void documents_free(Documents *documents) {
    while (documents->first != NULL) {
        documents_close(documents, documents->first);
    }
    free(documents->library);
}

bool documents_depend(const Document *document, const char *path) {
    const Module *module = document->analysis->program.modules;
    for (; module != NULL; module = module->next) {
        if (module == document->analysis->module || module->is_library) {
            continue;
        }
        char *real = find_real_path(module->file);
        bool is_same = strcmp(real, path) == 0;
        free(real);
        if (is_same) {
            return true;
        }
    }
    return false;
}
