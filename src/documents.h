// Role: hold the files open in the editor, and what the compiler understands of them, for
//       azur lsp.
// Receives: the texts sent by the editor, saved or not.
// Produces: an Analysis: the checked tree of a file and of everything it imports.

#ifndef AZUR_DOCUMENTS_H
#define AZUR_DOCUMENTS_H

#include "ast.h"

#include <stdbool.h>
#include <stddef.h>

// What the lexer, the parser and the checker say of a file, even a faulty one.
typedef struct {
    Program program;
    Diagnostics errors; // The same as azur check.
    const Module *module; // The file itself. NULL if the library of Azur is missing.
} Analysis;

typedef struct Document Document;
struct Document {
    char *uri;  // As the editor writes it.
    char *path; // Complete, see find_real_path.
    char *text;
    size_t length;
    Analysis *analysis; // Of text. Never NULL once the document is open.
    Document *next;
};

typedef struct {
    Document *first;
    char *library; // Folder of prelude.azr and std.
} Documents;

// A text that replaces the one of a file, for a single analysis.
typedef struct Replacement Replacement;
struct Replacement {
    char *path; // Complete, see find_real_path.
    char *text;
    size_t length;
    Replacement *next;
};

Document *documents_find(const Documents *documents, const char *uri); // Or NULL.
const Document *documents_find_path(const Documents *documents, const char *path); // Same.

// The address of a file, open or not. The caller must free it.
char *documents_uri_of(const Documents *documents, const char *path);

// Is it a file of the library of Azur? path is complete.
bool documents_is_library(const Documents *documents, const char *path);

// Opens a document, or changes its text, and analyzes it. The other documents that import it
// keep their analysis: see documents_depend.
Document *documents_set(Documents *documents, const char *uri, const char *text, size_t length);
void documents_close(Documents *documents, Document *document);
void documents_free(Documents *documents);

// Does the last analysis of document use this file?
bool documents_depend(const Document *document, const char *path);
void documents_analyze(const Documents *documents, Document *document);

// Analyzes a file with these replacements, which may be NULL. If has_cursor, cursor is the
// offset in the file of the name whose visible variables are wanted: see EditorRequest.
Analysis *analysis_create(const Documents *documents, const Replacement *replacements,
                          const char *path, bool has_cursor, size_t cursor);
void analysis_free(Analysis *analysis); // NULL is allowed.

// The text as an analysis would read it: from replacements, from the editor or from the disk.
// NULL if it is unreadable. The caller must free it.
char *documents_read(const Documents *documents, const Replacement *replacements,
                     const char *path, size_t *length);

// The file that contains text, a place in the source of one of the files. NULL if there is none.
const Module *find_module_of(const Program *program, const char *text);

#endif
