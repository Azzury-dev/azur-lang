// Role: third step, check names and types.
// Receives: the tree built by the parser.
// Produces: the same tree with its types filled in, or errors in
//           diagnostics.

#ifndef AZUR_CHECKER_H
#define AZUR_CHECKER_H

#include "ast.h"

#include <stdbool.h>

// Returns true if the program is correct. The tree stays with the caller in
// every case. A program to run needs main. A file that is only checked
// can go without it if it exports something, since it is then made to be imported.
bool checker_check(Diagnostics *diagnostics, Program *program, bool must_run);

#endif
