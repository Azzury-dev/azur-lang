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

// --- For azur lsp ---

// The names of print, int, error... and those of int, bool, c_int... NULL after the last one.
const char *checker_builtin_name(size_t index);
const char *checker_type_name(size_t index);

// To walk through the functions and the methods that module can use without writing the name of
// another module. previous is the last one found, or NULL to start. Returns NULL at the end.
// is_generic chooses between the ordinary ones and the methods for any {T} or {[K]: T}.
const Function *checker_next_visible(const Program *program, const Module *module,
                                     const Function *previous, bool is_generic);

// Can this method be called on a value of this type?
bool checker_accepts_receiver(const Function *method, const Type *type);

#endif
