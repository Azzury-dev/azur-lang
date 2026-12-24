// Role: helps checker.c to know which T? variables cannot be nil at this point of a function.
// Receives: the conditions, assignments and loops that checker.c goes through.
// Produces: is_not_nil, up to date in the visible variables.
//
// After "if x ~= nil then", x is no longer a T? but a T: this is is_not_nil. Only
// the variables of a function are tracked. A field, or a file-level local, could
// be modified elsewhere between the test and the use.

#include "checker_internal.h"

#include "memory.h"

#include <stdlib.h>

// Can a called function change it? What a nil test says would then no longer be certain.
static bool can_change_elsewhere(const Variable *variable) {
    return variable->is_global || variable->is_shared;
}

bool *save_not_nil(const Checker *checker) {
    size_t count = 0;
    for (const Variable *variable = checker->variables; variable != NULL;
         variable = variable->previous) {
        count++;
    }
    bool *saved = allocate(count * sizeof(bool));
    size_t index = 0;
    for (const Variable *variable = checker->variables; variable != NULL;
         variable = variable->previous) {
        saved[index++] = variable->is_not_nil;
    }
    return saved;
}

void restore_not_nil(Checker *checker, bool *saved) {
    size_t index = 0;
    for (Variable *variable = checker->variables; variable != NULL;
         variable = variable->previous) {
        variable->is_not_nil = saved[index++];
    }
    free(saved);
}

// Two paths join: we keep only what is certain on both.
void merge_not_nil(Checker *checker, bool *other) {
    size_t index = 0;
    for (Variable *variable = checker->variables; variable != NULL;
         variable = variable->previous) {
        variable->is_not_nil = variable->is_not_nil && other[index];
        index++;
    }
    free(other);
}

void forget_pcall(Checker *checker, const Variable *changed) {
    for (Variable *variable = checker->variables; variable != NULL;
         variable = variable->previous) {
        if (variable == changed || variable->not_nil_if_true == changed) {
            variable->not_nil_if_true = NULL;
        }
        if (variable == changed || variable->not_nil_if_false == changed) {
            variable->not_nil_if_false = NULL;
        }
    }
}

void learn_from(const Expression *condition, bool outcome) {
    TokenKind operator = condition->token.kind;
    if (condition->kind == EXPRESSION_UNARY && operator == TOKEN_NOT) {
        learn_from(condition->right, !outcome);
        return;
    }
    if (condition->kind == EXPRESSION_VARIABLE && condition->variable != NULL) {
        // The ok of a pcall. For the other variables, both are NULL.
        const Variable *variable = condition->variable->declared;
        Variable *learned = outcome ? variable->not_nil_if_true : variable->not_nil_if_false;
        // The type is unknown if the declaration is faulty.
        if (learned != NULL && learned->type->kind == TYPE_OPTIONAL &&
            !can_change_elsewhere(learned) && !can_change_elsewhere(variable)) {
            learned->is_not_nil = true;
        }
        return;
    }
    if (condition->kind != EXPRESSION_BINARY) {
        return;
    }
    // A true and has both sides true, a false or has both sides false.
    if (operator == (outcome ? TOKEN_AND : TOKEN_OR)) {
        learn_from(condition->left, outcome);
        learn_from(condition->right, outcome);
        return;
    }
    if (operator == (outcome ? TOKEN_NOT_EQUAL : TOKEN_EQUAL_EQUAL)) {
        const Expression *left = condition->left;
        const Expression *right = condition->right;
        const Expression *compared = left->kind == EXPRESSION_NIL ? right : left;
        bool has_nil = left->kind == EXPRESSION_NIL || right->kind == EXPRESSION_NIL;
        if (has_nil && compared->kind == EXPRESSION_VARIABLE &&
            compared->type->kind == TYPE_OPTIONAL &&
            !can_change_elsewhere(compared->variable)) {
            compared->variable->declared->is_not_nil = true;
        }
    }
}

void learn_value(Variable *variable, const Expression *value) {
    variable->is_not_nil = variable->type->kind == TYPE_OPTIONAL &&
                           !can_change_elsewhere(variable) &&
                           value->type->kind != TYPE_NIL &&
                           value->type->kind != TYPE_OPTIONAL &&
                           value->type->kind != TYPE_ANY; // An any can be nil.
}

// Before a loop: its body may put nil back into the variables it modifies,
// and then return to the start. We compare names, because the body is not yet
// checked: at worst, we forget one variable too many.
void forget_assigned(Checker *checker, const Statement *statement) {
    for (; statement != NULL; statement = statement->next) {
        if (statement->kind == STATEMENT_ASSIGN &&
            statement->place->kind == EXPRESSION_VARIABLE) {
            Variable *variable = find_variable(checker, statement->token);
            if (variable != NULL) {
                variable->is_not_nil = false;
                forget_pcall(checker, variable);
            }
        }
        forget_assigned(checker, statement->body);
        forget_assigned(checker, statement->else_body);
    }
}
