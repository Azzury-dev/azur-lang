// Role: load all the files of a program.
// Receives: the path of the main file and that of the library.
// Produces: a Program where each Module is read, in the order they must be processed.

#ifndef AZUR_MODULES_H
#define AZUR_MODULES_H

#include "ast.h"

#include <stdbool.h>

// Fills program, which must be empty. A module always comes after those it imports: the
// prelude is first, the main file last. Returns false after having
// reported an error. The caller must free program in every case.
// library is the folder of the files provided by Azur, with its final /.
// If program->editor.is_tolerant, everything that can be read is loaded despite the errors, and
// checker_check can still follow, unless program->modules has no main file: see ast_main_module.
bool modules_load(Diagnostics *diagnostics, Program *program, const char *library,
                  const char *main_path);

// Reads a single file, without the prelude or its imports: enough for azur fmt, not for
// checker_check.
bool modules_load_alone(Diagnostics *diagnostics, Program *program, const char *path);

// Same for a text that is already in memory. path is only used for the errors.
bool modules_parse_text(Diagnostics *diagnostics, Program *program, const char *path,
                        const char *text, size_t length);

#endif
