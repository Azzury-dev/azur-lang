// Role: assembles an executable.
// Receives: the object file of a program, and the program, for its C libraries.
// Produces: the executable.
//
// linker.c chooses the libraries. How to start the linker depends on the system: it is in
// linker_linux.c and linker_windows.c, and the Makefile takes the right one.

#ifndef AZUR_LINKER_H
#define AZUR_LINKER_H

#include "ast.h"

#include <stdbool.h>
#include <stddef.h>

// Returns false after reporting an error.
bool link_program(const Program *program, const char *object, const char *output);

// --- For linker_linux.c and linker_windows.c ---

typedef struct {
    const char *object;
    const char *folder; // That of the compiler, with a / at the end.
    const char *output;
    char **libraries; // Options like -lm.
    size_t library_count;
} LinkRequest;

bool linker_run(const LinkRequest *request);

// A list of arguments that grows. The texts are copied. NULL always follows the last one.
typedef struct {
    char **texts;
    size_t count;
} Arguments;
void arguments_add(Arguments *arguments, const char *text);
void arguments_free(Arguments *arguments);

#endif
