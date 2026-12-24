// Role: helps checker.c with the variables that an anonymous function uses from outside.
// Receives: the function being checked and the variable.
// Produces: whether the variable must be shared, and its copy in the function.

#include "checker_internal.h"

// What a function does with a name, anywhere in its body.
typedef struct {
    Token name;
    bool is_assigned;
    bool is_used_in_lambda;
} NameUse;

static void find_use_in_block(NameUse *use, const Statement *statement, bool in_lambda);

static void find_use(NameUse *use, const Expression *expression, bool in_lambda) {
    for (; expression != NULL; expression = expression->next) {
        bool is_name = expression->kind == EXPRESSION_VARIABLE ||
                       expression->kind == EXPRESSION_CALL;
        if (in_lambda && is_name && same_name(expression->token, use->name)) {
            use->is_used_in_lambda = true;
        }
        find_use(use, expression->left, in_lambda);
        find_use(use, expression->right, in_lambda);
        find_use(use, expression->arguments, in_lambda);
        find_use(use, expression->entry_key, in_lambda);
        if (expression->lambda != NULL) {
            find_use_in_block(use, expression->lambda->body, true);
        }
    }
}

static void find_use_in_block(NameUse *use, const Statement *statement, bool in_lambda) {
    for (; statement != NULL; statement = statement->next) {
        if (statement->kind == STATEMENT_ASSIGN &&
            statement->place->kind == EXPRESSION_VARIABLE &&
            same_name(statement->token, use->name)) {
            use->is_assigned = true;
        }
        find_use(use, statement->place, in_lambda);
        find_use(use, statement->value, in_lambda);
        find_use(use, statement->limit, in_lambda);
        find_use(use, statement->step, in_lambda);
        find_use_in_block(use, statement->body, in_lambda);
        find_use_in_block(use, statement->else_body, in_lambda);
    }
}

bool is_shared_name(const Checker *checker, Token name) {
    const Function *outermost = checker->function;
    while (outermost != NULL && outermost->outer != NULL) {
        outermost = outermost->outer;
    }
    if (outermost == NULL || !outermost->has_lambda || name.length == 0) {
        return false;
    }
    NameUse use = {.name = name};
    find_use_in_block(&use, outermost->body, false);
    for (const Contract *contract = outermost->contracts; contract != NULL;
         contract = contract->next) {
        find_use(&use, contract->condition, false);
    }
    return use.is_assigned && use.is_used_in_lambda;
}

Variable *capture_variable(Function *function, Variable *variable) {
    if (variable->is_global || variable->owner == function) {
        return variable;
    }
    Variable *outer = capture_variable(function->outer, variable);
    for (Capture *capture = function->captures; capture != NULL; capture = capture->next) {
        if (capture->outer == outer) {
            return &capture->inner;
        }
    }
    Capture *capture = ast_new_capture(function, outer);
    capture->inner = *outer;
    capture->inner.owner = function;
    return &capture->inner;
}
