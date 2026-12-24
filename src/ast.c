// Rôle : créer, afficher et libérer les nœuds de l'arbre.
// Reçoit : les jetons choisis par le parser.
// Produit : des nœuds décrits dans ast.h.

#include "ast.h"

#include <inttypes.h>
#include <stdlib.h>

// --- Création ---

// Mémoire remplie de zéros : les champs inutiles valent donc NULL.
static void *allocate_node(size_t size) {
    void *node = calloc(1, size);
    if (node == NULL) {
        // S'arrêter ici évite à tout le parser de tester chaque création.
        diagnostic_report_tool(DIAG_OUT_OF_MEMORY, NULL);
        exit(EXIT_FAILURE);
    }
    return node;
}

Expression *ast_new_expression(ExpressionKind kind, Token token) {
    Expression *expression = allocate_node(sizeof(Expression));
    expression->kind = kind;
    expression->token = token;
    return expression;
}

Statement *ast_new_statement(StatementKind kind, Token token) {
    Statement *statement = allocate_node(sizeof(Statement));
    statement->kind = kind;
    statement->token = token;
    return statement;
}

Parameter *ast_new_parameter(Token name, Token type_name) {
    Parameter *parameter = allocate_node(sizeof(Parameter));
    parameter->name = name;
    parameter->type_name = type_name;
    return parameter;
}

Function *ast_new_function(Token name) {
    Function *function = allocate_node(sizeof(Function));
    function->name = name;
    return function;
}

// --- Libération ---
// Dans chaque boucle, next est lu avant free : après, le nœud n'existe plus.

static void free_expressions(Expression *expression) {
    while (expression != NULL) {
        Expression *next = expression->next;
        free_expressions(expression->left);
        free_expressions(expression->right);
        free_expressions(expression->arguments);
        free(expression);
        expression = next;
    }
}

static void free_statements(Statement *statement) {
    while (statement != NULL) {
        Statement *next = statement->next;
        free_expressions(statement->value);
        free_expressions(statement->limit);
        free_expressions(statement->step);
        free_statements(statement->body);
        free_statements(statement->else_body);
        free(statement);
        statement = next;
    }
}

static void free_parameters(Parameter *parameter) {
    while (parameter != NULL) {
        Parameter *next = parameter->next;
        free(parameter);
        parameter = next;
    }
}

void ast_free_program(Program *program) {
    Function *function = program->functions;

    while (function != NULL) {
        Function *next = function->next;
        free_parameters(function->parameters);
        free_statements(function->body);
        free(function);
        function = next;
    }
    program->functions = NULL;
}

// --- Affichage ---

const char *ast_type_name(Type type) {
    switch (type) {
    case TYPE_INT:
        return "int";
    case TYPE_FLOAT:
        return "float";
    case TYPE_STRING:
        return "string";
    case TYPE_BOOL:
        return "bool";
    case TYPE_NOTHING:
    case TYPE_UNKNOWN:
        break;
    }
    // Ces deux-là ne s'écrivent pas en Azur : aucun message ne les cite.
    return "?";
}

static void print_token(Token token, FILE *output) {
    fwrite(token.start, 1, token.length, output);
}

static void print_call(const Expression *call, FILE *output) {
    print_token(call->token, output);
    fputc('(', output);
    for (const Expression *argument = call->arguments; argument != NULL;
         argument = argument->next) {
        ast_print_expression(argument, output);
        if (argument->next != NULL) {
            fputs(", ", output);
        }
    }
    fputc(')', output);
}

void ast_print_expression(const Expression *expression, FILE *output) {
    switch (expression->kind) {
    case EXPRESSION_INTEGER:
        // La valeur comprise, et non le texte : 007 s'affiche 7.
        fprintf(output, "%" PRId64, expression->token.int_value);
        break;
    case EXPRESSION_FLOAT:
    case EXPRESSION_STRING:
    case EXPRESSION_BOOLEAN:
    case EXPRESSION_VARIABLE:
        print_token(expression->token, output);
        break;
    case EXPRESSION_UNARY:
        fputc('(', output);
        print_token(expression->token, output);
        if (expression->token.kind == TOKEN_NOT) {
            fputc(' ', output);
        }
        ast_print_expression(expression->right, output);
        fputc(')', output);
        break;
    case EXPRESSION_BINARY:
        fputc('(', output);
        ast_print_expression(expression->left, output);
        fputc(' ', output);
        print_token(expression->token, output);
        fputc(' ', output);
        ast_print_expression(expression->right, output);
        fputc(')', output);
        break;
    case EXPRESSION_CALL:
        print_call(expression, output);
        break;
    }
}

static void print_indentation(int depth, FILE *output) {
    for (int i = 0; i < depth; i++) {
        fputs("  ", output);
    }
}

static void print_for_line(const Statement *statement, FILE *output) {
    fputs("for ", output);
    print_token(statement->token, output);
    fputs(" = ", output);
    ast_print_expression(statement->value, output);
    fputs(", ", output);
    ast_print_expression(statement->limit, output);
    if (statement->step != NULL) {
        fputs(", ", output);
        ast_print_expression(statement->step, output);
    }
    fputc('\n', output);
}

// Première ligne d'une instruction, sans ses blocs.
static void print_statement_line(const Statement *statement, FILE *output) {
    switch (statement->kind) {
    case STATEMENT_LOCAL:
        fputs("local ", output);
        print_token(statement->token, output);
        if (statement->has_type) {
            fputs(": ", output);
            print_token(statement->type_name, output);
        }
        fputs(" = ", output);
        break;
    case STATEMENT_ASSIGN:
        print_token(statement->token, output);
        fputs(" = ", output);
        break;
    case STATEMENT_CALL:
        break;
    case STATEMENT_IF:
        fputs("if ", output);
        break;
    case STATEMENT_WHILE:
        fputs("while ", output);
        break;
    case STATEMENT_FOR:
        print_for_line(statement, output);
        return;
    case STATEMENT_BREAK:
        fputs("break", output);
        break;
    case STATEMENT_RETURN:
        fputs(statement->value != NULL ? "return " : "return", output);
        break;
    }

    if (statement->value != NULL) {
        ast_print_expression(statement->value, output);
    }
    fputc('\n', output);
}

static void print_statements(const Statement *statement, int depth, FILE *output) {
    for (; statement != NULL; statement = statement->next) {
        print_indentation(depth, output);
        print_statement_line(statement, output);
        print_statements(statement->body, depth + 1, output);

        if (statement->else_body != NULL) {
            print_indentation(depth, output);
            fputs("else\n", output);
            print_statements(statement->else_body, depth + 1, output);
        }
    }
}

static void print_function_line(const Function *function, FILE *output) {
    fputs("function ", output);
    print_token(function->name, output);
    fputc('(', output);
    for (const Parameter *parameter = function->parameters; parameter != NULL;
         parameter = parameter->next) {
        print_token(parameter->name, output);
        fputs(": ", output);
        print_token(parameter->type_name, output);
        if (parameter->next != NULL) {
            fputs(", ", output);
        }
    }
    fputc(')', output);

    if (function->has_return_type) {
        fputs(": ", output);
        print_token(function->return_type_name, output);
    }
    fputc('\n', output);
}

void ast_print_program(const Program *program, FILE *output) {
    for (const Function *function = program->functions; function != NULL;
         function = function->next) {
        print_function_line(function, output);
        print_statements(function->body, 1, output);
    }
}
