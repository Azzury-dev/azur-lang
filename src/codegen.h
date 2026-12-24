// Role: fourth step, translate the tree into machine code with LLVM.
// Receives: a program accepted by the checker.
// Produces: an object file, or the LLVM code as text.
//
// Nothing here shows LLVM: all its calls stay in codegen.c.

#ifndef AZUR_CODEGEN_H
#define AZUR_CODEGEN_H

#include "ast.h"

#include <stdbool.h>

// These functions return false after printing a message. release asks for a faster
// program, without the contracts, but slower to compile.
bool codegen_write_object(Program *program, const char *object_path, bool release);

// Prints the LLVM code before optimization on stdout, easier to relate to the
// Azur code.
bool codegen_print_llvm(Program *program);

// To call only once, at the end of the compiler. LLVM reserves memory as soon as it
// is loaded, even if no code is generated.
void codegen_shutdown(void);

#endif
