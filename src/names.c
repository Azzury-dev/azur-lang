// Role: find what each name of a program designates, for azur lsp.
// Receives: a checked program, even a faulty one.
// Produces: each place where a name is written, with its declaration.
//
// The checker has already done the work: this file only walks the tree, and reads what the
// checker noted in it. What it did not understand has no type nor declaration here.

#include "names.h"

#include <stddef.h>

// Both kinds of walk share the same functions: one of the two visitors is NULL.
typedef struct {
    NameVisitor *visit_name;
    ExpressionVisitor *visit_expression;
    void *context;
    const Module *module;
} Walk;

static void walk_block(const Walk *walk, const Statement *statement);

bool token_touches(Token token, const char *place) {
    return token.length > 0 && place >= token.start && place <= token.start + token.length;
}

static bool is_in_module(const Module *module, Token token) {
    return token.length > 0 && token.start >= module->source &&
           token.start < module->source + module->length;
}

// A name that the checker made up, like result, is not in the source.
static void give_name(const Walk *walk, Name name) {
    if (walk->visit_name != NULL && is_in_module(walk->module, name.token)) {
        walk->visit_name(&name, walk->context);
    }
}

// --- One kind of name each ---

static void give_variable(const Walk *walk, Token token, const Variable *variable,
                          const Type *type) {
    const Variable *declared = variable->declared != NULL ? variable->declared : variable;
    give_name(walk, (Name){.kind = NAME_VARIABLE,
                           .token = token,
                           .declaration = declared->name.start,
                           .type = type != NULL ? type : variable->type});
}

static void give_declared(const Walk *walk, const Variable *variable) {
    give_variable(walk, variable->name, variable, NULL);
}

static void give_function(const Walk *walk, Token token, const Function *function) {
    give_name(walk, (Name){.kind = NAME_FUNCTION,
                           .token = token,
                           .declaration = function->name.start,
                           .function = function});
}

// owner is the type of the table, or NULL.
static void give_field(const Walk *walk, Token token, const Field *field, const Type *owner) {
    give_name(walk, (Name){.kind = NAME_FIELD,
                           .token = token,
                           .declaration = field->name.start,
                           .type = field->type,
                           .field = field,
                           .structure = owner != NULL ? owner->structure : NULL});
}

// structure is a type, an enum, or the case of an enum.
static void give_structure(const Walk *walk, Token token, const Structure *structure) {
    give_name(walk, (Name){.kind = structure->enumeration != NULL ? NAME_CASE : NAME_STRUCTURE,
                           .token = token,
                           .declaration = structure->name.start,
                           .structure = structure});
}

static void give_module(const Walk *walk, Token token) {
    for (const Import *import = walk->module->imports; token.length > 0 && import != NULL;
         import = import->next) {
        if (same_name(import->name, token)) {
            give_name(walk, (Name){.kind = NAME_MODULE,
                                   .token = token,
                                   .declaration = import->name.start,
                                   .import = import});
            return;
        }
    }
}

// --- Tree ---

static void walk_function(const Walk *walk, const Function *function);

static void give_names_of(const Walk *walk, const Expression *expression) {
    give_module(walk, expression->module);
    if (expression->variable != NULL) {
        give_variable(walk, expression->token, expression->variable, expression->type);
    }
    if (expression->function != NULL) {
        give_function(walk, expression->token, expression->function);
    }
    if (expression->field != NULL) {
        give_field(walk, expression->token, expression->field, expression->left->type);
    }
    if (expression->structure != NULL) {
        give_structure(walk, expression->token, expression->structure);
    }
    if (expression->builtin != BUILTIN_NONE) {
        give_name(walk, (Name){.kind = NAME_BUILTIN,
                               .token = expression->token,
                               .builtin = expression->builtin});
    }
}

// expression and those that follow it in the same list. table is the one that contains them,
// or NULL.
static void walk_expressions(const Walk *walk, const Expression *expression,
                             const Expression *table) {
    for (; expression != NULL; expression = expression->next) {
        if (walk->visit_expression != NULL) {
            walk->visit_expression(expression, walk->context);
        }
        give_names_of(walk, expression);
        if (expression->entry_field != NULL && table != NULL) {
            give_field(walk, expression->entry_name, expression->entry_field, table->type);
        }
        walk_expressions(walk, expression->left, NULL);
        walk_expressions(walk, expression->right, NULL);
        walk_expressions(walk, expression->entry_key, NULL);
        walk_expressions(walk, expression->arguments,
                         expression->kind == EXPRESSION_TABLE ? expression : NULL);
        if (expression->lambda != NULL) {
            walk_function(walk, expression->lambda);
        }
    }
}

static void give_parameters(const Walk *walk, const Parameter *parameter) {
    for (; parameter != NULL; parameter = parameter->next) {
        if (parameter->variable.name.length > 0) {
            give_declared(walk, &parameter->variable);
        }
    }
}

static void walk_block(const Walk *walk, const Statement *statement) {
    for (; statement != NULL; statement = statement->next) {
        const Variable *declared[] = {&statement->variable, &statement->pcall_result,
                                      &statement->pcall_message, &statement->element};
        for (size_t i = 0; i < sizeof(declared) / sizeof(declared[0]); i++) {
            if (declared[i]->type != NULL) {
                give_declared(walk, declared[i]);
            }
        }
        give_parameters(walk, statement->parameters);
        walk_expressions(walk, statement->place, NULL);
        walk_expressions(walk, statement->value, NULL);
        walk_expressions(walk, statement->limit, NULL);
        walk_expressions(walk, statement->step, NULL);
        walk_block(walk, statement->body);
        walk_block(walk, statement->else_body);
    }
}

// An anonymous function has no name to give: a local function is seen as a variable.
static void walk_function(const Walk *walk, const Function *function) {
    give_parameters(walk, function->parameters);
    for (const Contract *contract = function->contracts; contract != NULL;
         contract = contract->next) {
        walk_expressions(walk, contract->condition, NULL);
    }
    walk_block(walk, function->body);
}

static void walk_module(const Walk *walk) {
    walk_block(walk, walk->module->globals);
    for (const Function *function = walk->module->functions; function != NULL;
         function = function->next) {
        give_function(walk, function->name, function);
        walk_function(walk, function);
    }
}

// --- Outside of the functions ---

static void give_structures(const Walk *walk, const Structure *structure) {
    for (; structure != NULL; structure = structure->next) {
        give_structure(walk, structure->name, structure);
        give_structures(walk, structure->cases);
        const Type owner = {.kind = TYPE_STRUCT, .structure = (Structure *)structure};
        for (const Field *field = structure->fields; field != NULL; field = field->next) {
            give_field(walk, field->name, field, &owner);
        }
    }
}

static void give_imports(const Walk *walk) {
    for (const Import *import = walk->module->imports; import != NULL; import = import->next) {
        give_module(walk, import->name);
        give_name(walk, (Name){.kind = NAME_PATH,
                               .token = import->path,
                               .declaration = import->path.start,
                               .import = import});
    }
}

// The types written in the source are all in the list of the program.
static void give_types(const Walk *walk, const Program *program) {
    for (const Type *type = program->types.first; type != NULL; type = type->next) {
        const Structure *written = type->alias != NULL ? type->alias : type->structure;
        bool is_name = type->alias != NULL || type->kind == TYPE_STRUCT ||
                       type->kind == TYPE_ENUM;
        if (!is_name || !is_in_module(walk->module, type->token)) {
            continue;
        }
        give_module(walk, type->module);
        give_structure(walk, type->token, written);
    }
}

void names_visit(const Program *program, const Module *module, NameVisitor *visit,
                 void *context) {
    Walk walk = {.visit_name = visit, .context = context, .module = module};
    give_imports(&walk);
    give_structures(&walk, module->structures);
    give_types(&walk, program);
    walk_module(&walk);
}

void expressions_visit(const Module *module, ExpressionVisitor *visit, void *context) {
    Walk walk = {.visit_expression = visit, .context = context, .module = module};
    walk_module(&walk);
}

// --- Search ---

typedef struct {
    const char *place;
    Name *found;
    bool is_found;
} Search;

static void compare_place(const Name *name, void *context) {
    Search *search = context;
    if (!search->is_found && token_touches(name->token, search->place)) {
        *search->found = *name;
        search->is_found = true;
    }
}

bool names_find(const Program *program, const Module *module, const char *place, Name *found) {
    Search search = {.place = place, .found = found};
    names_visit(program, module, compare_place, &search);
    return search.is_found;
}
