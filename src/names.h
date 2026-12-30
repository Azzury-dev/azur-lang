// Role: find what each name of a program designates, for azur lsp.
// Receives: a checked program, even a faulty one.
// Produces: each place where a name is written, with its declaration.

#ifndef AZUR_NAMES_H
#define AZUR_NAMES_H

#include "ast.h"

#include <stdbool.h>

typedef enum {
    NAME_VARIABLE,
    NAME_FUNCTION,
    NAME_FIELD,
    NAME_STRUCTURE, // A type, or an enum.
    NAME_CASE,      // Of an enum: structure is the case.
    NAME_MODULE,  // The one after as, or before the dot in player.create.
    NAME_PATH,    // The text between quotes in an import.
    NAME_BUILTIN, // print, int... : see Builtin.
} NameKind;

// A field that is useless for a kind of name stays NULL.
typedef struct {
    NameKind kind;
    Token token;             // The name, where it is written.
    const char *declaration; // Same name where it is declared, in the source of a file: two names
                             // designate the same thing if it is equal. NULL for a builtin.
    const Type *type;        // Of a variable, here: Player and not Player? after a test of nil.
    const Function *function;
    const Field *field;
    const Structure *structure; // Also the one that contains field.
    const Import *import;
    Builtin builtin;
} Name;

typedef void NameVisitor(const Name *name, void *context);

// Calls visit for each name written in module. The same place can come twice.
void names_visit(const Program *program, const Module *module, NameVisitor *visit,
                 void *context);

// The name that place, in the source of module, touches. Returns false if there is none.
bool names_find(const Program *program, const Module *module, const char *place, Name *found);

typedef void ExpressionVisitor(const Expression *expression, void *context);

// Calls visit for each expression of module, those inside the others too.
void expressions_visit(const Module *module, ExpressionVisitor *visit, void *context);

// Is place in token, or just after its last character?
bool token_touches(Token token, const char *place);

#endif
