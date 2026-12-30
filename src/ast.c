// Role: create, print and free the tree's nodes.
// Receives: the tokens chosen by the parser.
// Produces: nodes described in ast.h.

#include "ast.h"

#include "memory.h"

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

bool same_name(Token a, Token b) {
    // memcmp refuses NULL, which an absent name holds (length 0).
    return a.length == b.length &&
           (a.length == 0 || memcmp(a.start, b.start, a.length) == 0);
}

// --- Creation ---

Expression *ast_new_expression(ExpressionKind kind, Token token) {
    Expression *expression = allocate(sizeof(Expression));
    expression->kind = kind;
    expression->token = token;
    return expression;
}

Statement *ast_new_statement(StatementKind kind, Token token) {
    Statement *statement = allocate(sizeof(Statement));
    statement->kind = kind;
    statement->token = token;
    return statement;
}

Parameter *ast_new_parameter(Token name, Type *type) {
    Parameter *parameter = allocate(sizeof(Parameter));
    parameter->name = name;
    parameter->type = type;
    return parameter;
}

Contract *ast_new_contract(Token keyword) {
    Contract *contract = allocate(sizeof(Contract));
    contract->keyword = keyword;
    return contract;
}

Function *ast_new_function(Token name) {
    Function *function = allocate(sizeof(Function));
    function->name = name;
    return function;
}

bool ast_is_extern(const Function *function) {
    return function->library.length > 0;
}

bool ast_has_local_name(const Function *lambda) {
    return lambda->name.kind == TOKEN_IDENTIFIER;
}

Capture *ast_new_capture(Function *lambda, Variable *outer) {
    Capture *capture = allocate(sizeof(Capture));
    capture->outer = outer;
    capture->next = lambda->captures;
    lambda->captures = capture;
    return capture;
}

Structure *ast_new_structure(Token name) {
    Structure *structure = allocate(sizeof(Structure));
    structure->name = name;
    return structure;
}

Import *ast_new_import(Token path, Token name) {
    Import *import = allocate(sizeof(Import));
    import->path = path;
    import->name = name;
    return import;
}

Module *ast_new_module(Program *program, char *file, char *source, Module *next) {
    Module *module = allocate(sizeof(Module));
    module->file = file;
    module->source = source;
    module->next = next;
    Module **slot = &program->modules;
    while (*slot != next) {
        slot = &(*slot)->next;
    }
    *slot = module;
    return module;
}

Module *ast_main_module(const Program *program) {
    Module *module = program->modules;
    while (module->next != NULL) {
        module = module->next;
    }
    return module;
}

Field *ast_new_field(Token name, Type *type) {
    Field *field = allocate(sizeof(Field));
    field->name = name;
    field->type = type;
    return field;
}

const Type *ast_value_type(const Expression *expression) {
    return expression->converted != NULL ? expression->converted : expression->type;
}

// --- Freeing ---
// In each loop, next is read before free: afterwards, the node no longer exists.

static void free_functions(Function *function);

static void free_expressions(Expression *expression) {
    while (expression != NULL) {
        Expression *next = expression->next;
        free_expressions(expression->left);
        free_expressions(expression->right);
        free_expressions(expression->arguments);
        free_expressions(expression->entry_key);
        free_functions(expression->lambda);
        free(expression);
        expression = next;
    }
}

void ast_free_expression(Expression *expression) {
    free_expressions(expression);
}

static void free_parameters(Parameter *parameter) {
    while (parameter != NULL) {
        Parameter *next = parameter->next;
        free(parameter);
        parameter = next;
    }
}

static void free_statements(Statement *statement) {
    while (statement != NULL) {
        Statement *next = statement->next;
        free_expressions(statement->place);
        free_expressions(statement->value);
        free_expressions(statement->limit);
        free_expressions(statement->step);
        free_statements(statement->body);
        free_statements(statement->else_body);
        free_parameters(statement->parameters);
        free(statement);
        statement = next;
    }
}

static void free_contracts(Contract *contract) {
    while (contract != NULL) {
        Contract *next = contract->next;
        free_expressions(contract->condition);
        free(contract);
        contract = next;
    }
}

static void free_structures(Structure *structure) {
    while (structure != NULL) {
        Structure *next = structure->next;
        Field *field = structure->fields;
        while (field != NULL) {
            Field *next_field = field->next;
            free(field);
            field = next_field;
        }
        free_structures(structure->cases);
        free(structure);
        structure = next;
    }
}

static void free_captures(Capture *capture) {
    while (capture != NULL) {
        Capture *next = capture->next;
        free(capture);
        capture = next;
    }
}

static void free_functions(Function *function) {
    while (function != NULL) {
        Function *next = function->next;
        free_captures(function->captures);
        free_parameters(function->parameters);
        free_contracts(function->contracts);
        free_statements(function->body);
        free(function);
        function = next;
    }
}

static void free_imports(Import *import) {
    while (import != NULL) {
        Import *next = import->next;
        free(import);
        import = next;
    }
}

void ast_free_program(Program *program) {
    while (program->modules != NULL) {
        Module *module = program->modules;
        program->modules = module->next;
        free_imports(module->imports);
        free_functions(module->functions);
        free_structures(module->structures);
        free_statements(module->globals);
        free(module->file);
        free(module->source);
        free(module->package_folder);
        free(module);
    }
    types_free(&program->types);
    free(program->project_folder);
}

// --- Printing ---

static void print_token(Token token, FILE *output) {
    fwrite(token.start, 1, token.length, output);
}

static void print_signature(const Function *function, FILE *output);
static void print_statements(const Statement *statement, int depth, FILE *output);

// Arguments of a call, or values of a table.
static void print_list(const Expression *expression, FILE *output) {
    for (; expression != NULL; expression = expression->next) {
        if (expression->entry_name.length > 0) {
            print_token(expression->entry_name, output);
            fputs(" = ", output);
        } else if (expression->entry_key != NULL) {
            fputc('[', output);
            ast_print_expression(expression->entry_key, output);
            fputs("] = ", output);
        }
        ast_print_expression(expression, output);
        if (expression->next != NULL) {
            fputs(", ", output);
        }
    }
}

static void print_module(const Expression *expression, FILE *output) {
    if (expression->module.length > 0) {
        print_token(expression->module, output);
        fputc('.', output);
    }
}

static void print_case(const Expression *expression, FILE *output) {
    const Expression *left = expression->left;
    if (left != NULL) {
        ast_print_expression(left, output);
    }
    if (left != NULL && left->kind == EXPRESSION_FIELD) {
        fputc('(', output);
        print_list(expression->arguments, output);
        fputc(')', output);
        return;
    }
    fputs(left != NULL ? "." : "", output);
    print_token(expression->token, output);
}

void ast_print_expression(const Expression *expression, FILE *output) {
    switch (expression->kind) {
    case EXPRESSION_INTEGER:
        // The value understood, and not the text: 007 prints as 7.
        fprintf(output, "%" PRId64, expression->token.int_value);
        break;
    case EXPRESSION_FLOAT:
    case EXPRESSION_STRING:
    case EXPRESSION_BOOLEAN:
    case EXPRESSION_NIL:
    case EXPRESSION_TEXT:
        print_token(expression->token, output);
        break;
    case EXPRESSION_VARIABLE:
        print_module(expression, output);
        print_token(expression->token, output);
        break;
    case EXPRESSION_FUNCTION:
        fputs("function", output);
        print_signature(expression->lambda, output);
        print_statements(expression->lambda->body, 1, output);
        fputs("end", output);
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
        if (expression->left != NULL) {
            ast_print_expression(expression->left, output);
        } else {
            print_module(expression, output);
            print_token(expression->token, output);
        }
        fputc('(', output);
        print_list(expression->arguments, output);
        fputc(')', output);
        break;
    case EXPRESSION_METHOD_CALL:
        ast_print_expression(expression->arguments, output);
        fputc(':', output);
        print_token(expression->token, output);
        fputc('(', output);
        print_list(expression->arguments->next, output);
        fputc(')', output);
        break;
    case EXPRESSION_TABLE:
        fputc('{', output);
        print_list(expression->arguments, output);
        fputc('}', output);
        break;
    case EXPRESSION_FIELD:
        ast_print_expression(expression->left, output);
        fputc('.', output);
        print_token(expression->token, output);
        break;
    case EXPRESSION_INDEX:
        ast_print_expression(expression->left, output);
        fputc('[', output);
        ast_print_expression(expression->right, output);
        fputc(']', output);
        break;
    case EXPRESSION_CASE:
        print_case(expression, output);
        break;
    case EXPRESSION_OLD_VALUE:
        ast_print_expression(expression->place, output);
        break;
    case EXPRESSION_MISSING:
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

static void print_for_each_line(const Statement *statement, FILE *output) {
    fputs("for ", output);
    print_token(statement->variable.name, output);
    if (statement->element.name.length > 0) {
        fputs(", ", output);
        print_token(statement->element.name, output);
    }
    fputs(" in ", output);
    print_token(statement->token, output);
    fputc('(', output);
    ast_print_expression(statement->value, output);
    fputs(")\n", output);
}

static void print_pcall_line(const Statement *statement, FILE *output) {
    const Token names[] = {statement->variable.name, statement->pcall_result.name,
                           statement->pcall_message.name};
    for (int i = 0; i < 3 && names[i].length > 0; i++) {
        fputs(i == 0 ? "local " : ", ", output);
        print_token(names[i], output);
    }
    fputs(names[0].length > 0 ? " = pcall " : "pcall ", output);
    ast_print_expression(statement->value, output);
    fputc('\n', output);
}

static void print_case_line(const Statement *statement, FILE *output) {
    fputs("case ", output);
    print_token(statement->token, output);
    for (const Parameter *parameter = statement->parameters; parameter != NULL;
         parameter = parameter->next) {
        fputs(parameter == statement->parameters ? "(" : ", ", output);
        print_token(parameter->name, output);
    }
    fputs(statement->parameters != NULL ? ")\n" : "\n", output);
}

// First line of a statement, without its blocks.
static void print_statement_line(const Statement *statement, FILE *output) {
    switch (statement->kind) {
    case STATEMENT_LOCAL:
        fputs("local ", output);
        print_token(statement->token, output);
        if (statement->type != NULL) {
            fprintf(output, ": %s", statement->type->name);
        }
        fputs(" = ", output);
        break;
    case STATEMENT_PCALL:
        print_pcall_line(statement, output);
        return;
    case STATEMENT_ASSIGN:
        ast_print_expression(statement->place, output);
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
    case STATEMENT_FOR_EACH:
        print_for_each_line(statement, output);
        return;
    case STATEMENT_MATCH:
        fputs("match ", output);
        break;
    case STATEMENT_CASE:
        print_case_line(statement, output);
        return;
    case STATEMENT_BREAK:
    case STATEMENT_CONTINUE:
        print_token(statement->token, output);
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

        if (statement->else_body != NULL || statement->else_token.length > 0) {
            print_indentation(depth, output);
            fputs("else\n", output);
            print_statements(statement->else_body, depth + 1, output);
        }
    }
}

// Parameters, result and end of the line.
static void print_signature(const Function *function, FILE *output) {
    fputc('(', output);
    for (const Parameter *parameter = function->parameters; parameter != NULL;
         parameter = parameter->next) {
        print_token(parameter->name, output);
        if (parameter->type != NULL) {
            fprintf(output, ": %s", parameter->type->name);
        }
        if (parameter->next != NULL) {
            fputs(", ", output);
        }
    }
    fputc(')', output);
    if (function->return_type != NULL) {
        fprintf(output, ": %s", function->return_type->name);
    }
    fputc('\n', output);
}

static void print_function_line(const Function *function, FILE *output) {
    fputs(function->is_exported ? "export " : "", output);
    if (ast_is_extern(function)) {
        fputs("extern ", output);
        print_token(function->library, output);
        fputc(' ', output);
    }
    fputs("function ", output);
    if (function->receiver != NULL) {
        fprintf(output, "%s.", function->receiver->name);
    }
    print_token(function->name, output);
    print_signature(function, output);
}

static void print_fields(const Field *field, FILE *output) {
    for (; field != NULL; field = field->next) {
        fputs(field->is_weak ? "weak " : "", output);
        print_token(field->name, output);
        fprintf(output, ": %s%s", field->type->name, field->next != NULL ? ", " : "");
    }
}

static void print_enum(const Structure *structure, FILE *output) {
    fputs(structure->is_exported ? "export enum " : "enum ", output);
    print_token(structure->name, output);
    fputs(" = {", output);
    for (const Structure *choice = structure->cases; choice != NULL; choice = choice->next) {
        print_token(choice->name, output);
        if (choice->fields != NULL) {
            fputc('(', output);
            print_fields(choice->fields, output);
            fputc(')', output);
        }
        fputs(choice->next != NULL ? ", " : "", output);
    }
    fputs("}\n", output);
}

static void print_structure(const Structure *structure, FILE *output) {
    if (structure->cases != NULL) {
        print_enum(structure, output);
        return;
    }
    fputs(structure->is_exported ? "export type " : "type ", output);
    print_token(structure->name, output);
    if (structure->alias != NULL) {
        fprintf(output, " = %s\n", structure->alias->name);
        return;
    }
    fputs(" = {", output);
    print_fields(structure->fields, output);
    fputs("}\n", output);
}

void ast_print_module(const Module *module, FILE *output) {
    for (const Import *import = module->imports; import != NULL; import = import->next) {
        fputs("import ", output);
        print_token(import->path, output);
        fputs(" as ", output);
        print_token(import->name, output);
        fputc('\n', output);
    }
    for (const Structure *structure = module->structures; structure != NULL;
         structure = structure->next) {
        print_structure(structure, output);
    }
    print_statements(module->globals, 0, output);
    for (const Function *function = module->functions; function != NULL;
         function = function->next) {
        print_function_line(function, output);
        for (const Contract *contract = function->contracts; contract != NULL;
             contract = contract->next) {
            fprintf(output, "  %s ", token_kind_name(contract->keyword.kind));
            ast_print_expression(contract->condition, output);
            fputc('\n', output);
        }
        print_statements(function->body, 1, output);
    }
}
