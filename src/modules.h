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
bool modules_load(Diagnostics *diagnostics, Program *program, const char *library,
                  const char *main_path);

// Reads a single file, without the prelude or its imports: enough for azur fmt, not for
// checker_check.
bool modules_load_alone(Diagnostics *diagnostics, Program *program, const char *path);

#endif
