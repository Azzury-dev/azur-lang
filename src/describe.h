// Role: explain a name to the user of an editor, for azur lsp.
// Receives: what the name designates.
// Produces: its declaration in Azur, and the comment that the author wrote about it.

#ifndef AZUR_DESCRIBE_H
#define AZUR_DESCRIBE_H

#include "names.h"
#include "text.h"

// A function that Azur knows without declaring it anywhere: print, int...
typedef struct {
    const char *name;
    const char *parameter; // The only one.
    const char *result;    // Follows the parenthesis.
    const char *comment;
} BuiltinDescription;

const BuiltinDescription *describe_builtin(const char *name, size_t length); // Or NULL.

// function Player.heal(self: Player, amount: int): int
void describe_function(Text *output, const Function *function);
// name: type
void describe_parameter(Text *output, const Parameter *parameter);
// type Player = { ... }, with a line for each field.
// The case of an enum: Circle(radius: float).
void describe_case(Text *output, const Structure *choice);
void describe_structure(Text *output, const Structure *structure);

// The lines of comment just above declaration, a place in the source of a file of program. Adds
// nothing if there is none.
void describe_comment(Text *output, const Program *program, const char *declaration);
// Same, and also the comment after the field on its line.
void describe_field_comment(Text *output, const Program *program, const char *declaration);

// Everything about a name, in Markdown.
void describe_name(Text *output, const Program *program, const Name *name);

#endif
