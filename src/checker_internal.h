// Role: what checker.c shares with the files that help it: suggestions.c, captures.c and
// nil_tracking.c. No other file includes it.

#ifndef AZUR_CHECKER_INTERNAL_H
#define AZUR_CHECKER_INTERNAL_H

#include "ast.h"

#include <stdbool.h>

typedef struct {
    Diagnostics *diagnostics;
    Module *modules;       // All the files. A module follows those it imports.
    const Module *module;  // File being checked.
    TypeList *types;       // Receives the inferred types.
    Function *function;   // Function whose body is being checked.
    Variable *variables;  // Visible variables, the most recent first.
    int block_depth;
    int loop_depth;       // Number of loops around the statement.
    bool in_global;       // While computing a file-level local.
    bool in_extern;       // While checking an extern signature.
    bool loop_has_break;  // A break was seen in the current loop.
    // While checking an instance of a generic method: the call that needs it, and its file.
    Token instance_call;
    const char *instance_file;
    Program *program;     // To note what codegen.c must know: has_pcall, has_callbacks.
} Checker;

// The visible variable of this name, or NULL.
Variable *find_variable(const Checker *checker, Token name);

// --- suggestions.c ---

// Closest name found so far.
typedef struct {
    Token wanted;
    Token best; // Length 0: nothing close enough.
    int best_distance;
} Suggestion;

Suggestion start_suggestion(Token wanted);
void consider_name(Suggestion *suggestion, Token candidate);

// --- captures.c ---

// Must the variable name, about to be declared, live in a box? We compare names, because
// what follows is not yet checked: at worst, a box is useless.
bool is_shared_name(const Checker *checker, Token name);

// variable as function sees it: itself, or a copy if it belongs to an outer function. A
// function in between captures it too.
Variable *capture_variable(Function *function, Variable *variable);

// --- nil_tracking.c ---

// Copy of is_not_nil for all the visible variables. To give back to restore_not_nil or
// merge_not_nil, which free it.
bool *save_not_nil(const Checker *checker);
void restore_not_nil(Checker *checker, bool *saved);
void merge_not_nil(Checker *checker, bool *other);

// variable is going to change: what the ok of a pcall tells us no longer holds for it.
void forget_pcall(Checker *checker, const Variable *changed);

// Retains what an already checked condition tells us, if it is outcome.
void learn_from(const Expression *condition, bool outcome);

// value has just been stored in variable.
void learn_value(Variable *variable, const Expression *value);

// Before a loop: its body can put nil back into the variables that it modifies.
void forget_assigned(Checker *checker, const Statement *statement);

#endif
