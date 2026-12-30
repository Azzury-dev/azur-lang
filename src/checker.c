// Role: third step, check names and types.
// Receives: the tree built by the parser.
// Produces: the same tree with its types filled in, or errors in
//           diagnostics.
//
// There are two passes: first the signatures of all the functions, then
// their bodies. A function can thus be called before its definition.
//
// The checker continues after an error. What is faulty receives
// TYPE_UNKNOWN, a type that all the rules silently accept: a fault
// therefore does not cause others further on.

#include "checker.h"

#include "checker_internal.h"
#include "memory.h"
#include "parser.h"
#include "text.h"

#include <stdlib.h>
#include <string.h>

static SourcePosition error_at(const Checker *checker, Token token) {
    return (SourcePosition){checker->diagnostics, token.line, token.column};
}

// --- Lookup ---

typedef struct {
    Token name;
    Builtin builtin;
} BuiltinName;

static const BuiltinName builtin_names[] = {
    {{.start = "print", .length = 5}, BUILTIN_PRINT},
    {{.start = "int", .length = 3}, BUILTIN_INT},
    {{.start = "float", .length = 5}, BUILTIN_FLOAT},
    {{.start = "string", .length = 6}, BUILTIN_STRING},
    {{.start = "error", .length = 5}, BUILTIN_ERROR},
    {{.start = "type", .length = 4}, BUILTIN_TYPE},
};
static const size_t builtin_count = sizeof(builtin_names) / sizeof(builtin_names[0]);

static Builtin find_builtin(Token name) {
    for (size_t i = 0; i < builtin_count; i++) {
        if (same_name(builtin_names[i].name, name)) {
            return builtin_names[i].builtin;
        }
    }
    return BUILTIN_NONE;
}

static Structure *find_structure(const Module *module, Token name) {
    for (Structure *structure = module->structures; structure != NULL;
         structure = structure->next) {
        if (same_name(structure->name, name)) {
            return structure;
        }
    }
    return NULL;
}

static bool is_imported(const Checker *checker, const Module *module) {
    for (const Import *import = checker->module->imports; import != NULL;
         import = import->next) {
        if (import->module == module) {
            return true;
        }
    }
    return false;
}

// True if the current file can use this function without writing a module name.
// The prelude's extern functions are only for the prelude.
static bool is_visible(const Checker *checker, const Function *function) {
    if (function->module == checker->module) {
        return true;
    }
    if (function->module->is_prelude) {
        return function->is_exported;
    }
    if (function->receiver == NULL || !function->is_exported) {
        return false;
    }
    // bob:heal() has no room for the module name. A method written in the same
    // file as its type therefore follows it everywhere, even where this file is not imported.
    const Structure *structure = function->receiver->structure;
    return is_imported(checker, function->module) ||
           (structure != NULL &&
            find_structure(function->module, structure->name) == structure);
}

// To walk through all the functions visible from the current file. previous is
// the last one found, or NULL to start. Returns NULL at the end.
// is_generic chooses between the ordinary functions and the generic methods.
static Function *next_visible(const Checker *checker, const Function *previous,
                              bool is_generic) {
    const Module *module = previous != NULL ? previous->module : checker->modules;
    Function *function = previous != NULL ? previous->next : module->functions;
    while (true) {
        for (; function != NULL; function = function->next) {
            if (function->is_generic == is_generic && is_visible(checker, function)) {
                return function;
            }
        }
        module = module->next;
        if (module == NULL) {
            return NULL;
        }
        function = module->functions;
    }
}

static Function *next_function(const Checker *checker, const Function *previous) {
    return next_visible(checker, previous, false);
}

// Function of this module, even private.
static Function *find_module_function(const Module *module, Token name) {
    for (Function *function = module->functions; function != NULL;
         function = function->next) {
        if (function->receiver == NULL && same_name(function->name, name)) {
            return function;
        }
    }
    return NULL;
}

// A function of the current file hides the one that Azur provides under the same name.
static Function *find_function(const Checker *checker, Token name) {
    Function *own = find_module_function(checker->module, name);
    if (own != NULL) {
        return own;
    }
    for (Function *function = next_function(checker, NULL); function != NULL;
         function = next_function(checker, function)) {
        if (function->receiver == NULL && same_name(function->name, name)) {
            return function;
        }
    }
    return NULL;
}

// Method of the library written for all the arrays or all the dictionaries, or NULL.
static Function *find_generic_method(const Checker *checker, const Type *receiver,
                                     Token name) {
    for (Function *method = next_visible(checker, NULL, true); method != NULL;
         method = next_visible(checker, method, true)) {
        if (method->receiver->kind == receiver->kind && same_name(method->name, name)) {
            return method;
        }
    }
    return NULL;
}

// is_own chooses between the methods written in the current file and those of the others.
static Function *find_method_in(const Checker *checker, const Type *receiver, Token name,
                                bool is_own) {
    for (Function *function = next_function(checker, NULL); function != NULL;
         function = next_function(checker, function)) {
        if (function->receiver != NULL && (function->module == checker->module) == is_own &&
            same_type(function->receiver, receiver) && same_name(function->name, name)) {
            return function;
        }
    }
    return NULL;
}

// A method of the current file hides the one that Azur provides under the same name.
static Function *find_method(const Checker *checker, const Type *receiver, Token name) {
    Function *own = find_method_in(checker, receiver, name, true);
    return own != NULL ? own : find_method_in(checker, receiver, name, false);
}

// Module imported under this name, or NULL.
static const Module *find_import(const Checker *checker, Token name) {
    for (const Import *import = checker->module->imports; import != NULL;
         import = import->next) {
        if (same_name(import->name, name)) {
            return import->module;
        }
    }
    return NULL;
}

static Structure *find_case(const Structure *enumeration, Token name) {
    for (Structure *choice = enumeration->cases; choice != NULL; choice = choice->next) {
        if (same_name(choice->name, name)) {
            return choice;
        }
    }
    return NULL;
}

static const Field *find_field(const Structure *structure, Token name) {
    for (const Field *field = structure->fields; field != NULL; field = field->next) {
        if (same_name(field->name, name)) {
            return field;
        }
    }
    return NULL;
}

Variable *find_variable(const Checker *checker, Token name) {
    for (Variable *variable = checker->variables; variable != NULL;
         variable = variable->previous) {
        if (same_name(variable->name, name)) {
            return variable;
        }
    }
    return NULL;
}

// --- Variables ---

// Keeps the variables visible where the user of an editor writes.
static void notice_cursor(Checker *checker, Token token) {
    EditorRequest *editor = &checker->program->editor;
    if (editor->cursor != NULL && token.start == editor->cursor) {
        editor->visible = checker->variables;
    }
}

static void report_unknown_variable(Checker *checker, Token name) {
    // A file-level local that is not visible is declared further down: it is computed later.
    for (const Statement *global = checker->module->globals; global != NULL;
         global = global->next) {
        if (same_name(global->token, name)) {
            diagnostic_report_source(error_at(checker, name), DIAG_GLOBAL_TOO_EARLY,
                                     token_text(name));
            return;
        }
    }
    if (find_import(checker, name) != NULL) {
        diagnostic_report_source(error_at(checker, name), DIAG_MODULE_VALUE, token_text(name));
        return;
    }
    Suggestion suggestion = start_suggestion(name);
    for (const Variable *variable = checker->variables; variable != NULL;
         variable = variable->previous) {
        consider_name(&suggestion, variable->name);
    }
    diagnostic_report_unknown(error_at(checker, name), DIAG_UNKNOWN_VARIABLE,
                              token_text(name), token_text(suggestion.best));
}

// Makes the variable visible until the end of the block. It is stored in its
// tree node: nothing to allocate or free here.
static void declare_variable(Checker *checker, Variable *variable, Token name,
                             const Type *type) {
    const Variable *existing = find_variable(checker, name);
    const Token ignored = {.start = "_", .length = 1}; // Name of the values nobody reads.
    if (existing != NULL && existing->block_depth == checker->block_depth &&
        !same_name(name, ignored)) {
        diagnostic_report_duplicate(error_at(checker, name), DIAG_DUPLICATE_VARIABLE,
                                    token_text(name), existing->name.line);
        // We no longer know which of the two is wanted afterwards.
        type = &type_unknown;
    }

    variable->name = name;
    variable->type = type;
    variable->block_depth = checker->block_depth;
    variable->is_assigned = false;
    variable->is_not_nil = false;
    variable->is_global = checker->in_global;
    variable->owner = checker->function;
    variable->declared = variable;
    bool can_be_assigned = !variable->is_counter && !variable->is_function;
    variable->is_shared = can_be_assigned && is_shared_name(checker, name);
    variable->not_nil_if_true = NULL;
    variable->not_nil_if_false = NULL;
    variable->previous = checker->variables;
    checker->variables = variable;
}

// To call for each local and each parameter: in a file, a name designates either a variable
// or a function, never both. The functions of Azur are not refused: otherwise, adding one
// to Azur would break the programs that already have a variable with this name.
static void check_variable_name(Checker *checker, Token name) {
    if (find_module_function(checker->module, name) != NULL) {
        diagnostic_report_source(error_at(checker, name), DIAG_NAME_OF_FUNCTION,
                                 token_text(name));
    }
}

static void enter_block(Checker *checker) {
    checker->block_depth++;
}

static void leave_block(Checker *checker) {
    while (checker->variables != NULL &&
           checker->variables->block_depth == checker->block_depth) {
        checker->variables = checker->variables->previous;
    }
    checker->block_depth--;
}

// --- Types ---

typedef struct {
    Token name;
    TypeKind kind;
} BasicType;

static const BasicType basic_types[] = {
    {{.start = "int", .length = 3}, TYPE_INT},
    {{.start = "float", .length = 5}, TYPE_FLOAT},
    {{.start = "bool", .length = 4}, TYPE_BOOL},
    {{.start = "string", .length = 6}, TYPE_STRING},
    {{.start = "any", .length = 3}, TYPE_ANY},
    {{.start = "c_int", .length = 5}, TYPE_C_INT},
    {{.start = "c_string", .length = 8}, TYPE_C_STRING},
    {{.start = "c_pointer", .length = 9}, TYPE_C_POINTER},
};
static const size_t basic_type_count = sizeof(basic_types) / sizeof(basic_types[0]);

// TYPE_UNKNOWN if this name is not that of a type provided by Azur.
static TypeKind find_basic_type(Token name) {
    for (size_t i = 0; i < basic_type_count; i++) {
        if (same_name(basic_types[i].name, name)) {
            return basic_types[i].kind;
        }
    }
    return TYPE_UNKNOWN;
}

static void report_unknown_type(Checker *checker, Token name) {
    Suggestion suggestion = start_suggestion(name);
    for (size_t i = 0; i < basic_type_count; i++) {
        consider_name(&suggestion, basic_types[i].name);
    }
    for (const Structure *structure = checker->module->structures; structure != NULL;
         structure = structure->next) {
        consider_name(&suggestion, structure->name);
    }
    diagnostic_report_unknown(error_at(checker, name), DIAG_UNKNOWN_TYPE,
                              token_text(name), token_text(suggestion.best));
}

static bool is_c_type(const Type *type) {
    return type->kind == TYPE_C_INT || type->kind == TYPE_C_STRING;
}

static bool is_optional_pointer(const Type *type) {
    return type->kind == TYPE_OPTIONAL && type->element->kind == TYPE_C_POINTER;
}

// Type in Azur of what C gives: an address or a string can always be NULL.
static const Type *type_from_c(Checker *checker, const Type *type) {
    switch (type->kind) {
    case TYPE_C_INT:
        return &type_int;
    case TYPE_C_STRING:
        return &type_optional_string;
    case TYPE_C_POINTER:
        // type is already resolved: nobody will modify it despite the conversion.
        return types_new_optional(checker->types, (Type *)type, type->token);
    default:
        return type;
    }
}

static const Type *type_to_c(Checker *checker, const Type *type);

// Type of the Azur function to give to an extern function that expects one: C gives its
// parameters and receives its result.
static const Type *callback_type(Checker *checker, const Type *type) {
    Type *result = types_new_function(checker->types, type->token);
    result->is_resolved = true;
    for (size_t i = 0; i < type->parameter_count; i++) {
        types_add_parameter(result, (Type *)type_from_c(checker, type->parameters[i]));
    }
    types_set_result(result, type->element != NULL
                                 ? (Type *)type_to_c(checker, type->element)
                                 : NULL);
    return result;
}

// Type in Azur of what is given to C.
static const Type *type_to_c(Checker *checker, const Type *type) {
    switch (type->kind) {
    case TYPE_C_INT:
        return &type_int;
    case TYPE_C_STRING:
        return &type_string;
    case TYPE_FUNCTION:
        return callback_type(checker, type);
    default:
        return type;
    }
}

// Type of the function seen by whoever calls it. The types it uses are already resolved:
// nobody will modify them despite the conversions.
static const Type *function_type(Checker *checker, const Function *function) {
    // The library exchanges its values with the runtime as they are.
    bool is_converted = ast_is_extern(function) && !function->module->is_library;
    Type *type = types_new_function(checker->types, function->name);
    for (const Parameter *parameter = function->parameters; parameter != NULL;
         parameter = parameter->next) {
        const Type *seen = is_converted ? type_to_c(checker, parameter->type) : parameter->type;
        types_add_parameter(type, (Type *)seen);
    }
    const Type *result = function->return_type;
    if (result != NULL && is_converted) {
        result = type_from_c(checker, result);
    }
    types_set_result(type, (Type *)result);
    return type;
}

static const Type *result_type(const Type *function) {
    return function->element != NULL ? function->element : &type_nothing;
}

static SourceText type_text(const Type *type) {
    return (SourceText){type->name, strlen(type->name)};
}

static const Type *resolve_type(Checker *checker, Type *type);

static DiagnosticKind optional_element_error(TypeKind kind) {
    return kind == TYPE_ARRAY        ? DIAG_ARRAY_OF_OPTIONAL
           : kind == TYPE_DICTIONARY ? DIAG_DICTIONARY_OF_OPTIONAL
                                     : DIAG_DOUBLE_OPTIONAL;
}

static void resolve_key(Checker *checker, Type *dictionary) {
    const Type *key = resolve_type(checker, dictionary->key);
    if (key->kind != TYPE_STRING && key->kind != TYPE_INT) {
        if (key->kind != TYPE_UNKNOWN) {
            diagnostic_report_source(error_at(checker, dictionary->token),
                                     DIAG_WRONG_KEY_TYPE, type_text(dictionary));
        }
        dictionary->kind = TYPE_UNKNOWN;
    }
}

// For T?, {T} and {[K]: T}. T can never itself be a U?.
static void resolve_derived(Checker *checker, Type *type) {
    TypeKind element = resolve_type(checker, type->element)->kind;
    if (element == TYPE_OPTIONAL) {
        diagnostic_report_source(error_at(checker, type->token),
                                 optional_element_error(type->kind), type_text(type));
    }
    bool is_optional_any = type->kind == TYPE_OPTIONAL && element == TYPE_ANY;
    if (is_optional_any) {
        diagnostic_report_source(error_at(checker, type->token), DIAG_OPTIONAL_ANY,
                                 type_text(type));
    }
    if (element == TYPE_OPTIONAL || element == TYPE_UNKNOWN || is_optional_any) {
        type->kind = TYPE_UNKNOWN;
    }
}

// The type that an alias names. It can use other aliases, in any order, but not itself: it would
// have no end. A struct can contain itself, since it is only a reference.
static const Type *resolve_alias(Checker *checker, Structure *structure) {
    structure->is_resolving = true;
    const Type *type = resolve_type(checker, structure->alias);
    structure->is_resolving = false;
    return type;
}

// type is the name of structure, a struct or an alias.
static void use_structure(Checker *checker, Type *type, Structure *structure) {
    if (structure->alias == NULL) {
        type->kind = structure->cases != NULL ? TYPE_ENUM : TYPE_STRUCT;
        type->structure = structure;
        return;
    }
    type->alias = structure;
    if (structure->is_resolving) {
        diagnostic_report_source(error_at(checker, type->token), DIAG_ALIAS_CYCLE,
                                 token_text(type->token));
        type->kind = TYPE_UNKNOWN;
        return;
    }
    types_follow_alias(type, resolve_alias(checker, structure));
}

// For player.Player. Returns NULL after reporting an error.
static Structure *find_imported_structure(Checker *checker, const Type *type) {
    // The parser only creates this kind of type for an imported module.
    Structure *structure = find_structure(find_import(checker, type->module), type->token);
    if (structure == NULL || !structure->is_exported) {
        diagnostic_report_source(error_at(checker, type->token),
                                 structure == NULL ? DIAG_UNKNOWN_IN_MODULE : DIAG_PRIVATE,
                                 token_text(type->token));
        return NULL;
    }
    return structure;
}

static const Type *resolve_function(Checker *checker, Type *type) {
    bool valid = type->element == NULL ||
                 resolve_type(checker, type->element)->kind != TYPE_UNKNOWN;
    for (size_t i = 0; i < type->parameter_count; i++) {
        valid = resolve_type(checker, type->parameters[i])->kind != TYPE_UNKNOWN && valid;
    }
    return valid ? type : &type_unknown;
}

// Replaces a type written in the source with what it designates. Returns that type.
static const Type *resolve_type(Checker *checker, Type *type) {
    if (type->is_resolved) {
        return type;
    }
    type->is_resolved = true;
    if (type->kind == TYPE_FUNCTION) {
        type->kind = resolve_function(checker, type)->kind;
        return type;
    }
    if (type->key != NULL) {
        resolve_key(checker, type);
    }
    if (type->element != NULL) {
        resolve_derived(checker, type);
        return type;
    }
    if (type->module.length > 0) {
        Structure *imported = find_imported_structure(checker, type);
        type->kind = TYPE_UNKNOWN;
        if (imported != NULL) {
            use_structure(checker, type, imported);
        }
        return type;
    }
    type->kind = find_basic_type(type->token);
    if (is_c_type(type) && !checker->in_extern) {
        diagnostic_report_source(error_at(checker, type->token), DIAG_C_TYPE_OUTSIDE,
                                 token_text(type->token));
        type->kind = TYPE_UNKNOWN;
        return type;
    }
    if (type->kind != TYPE_UNKNOWN) {
        return type;
    }
    Structure *structure = find_structure(checker->module, type->token);
    if (structure != NULL) {
        use_structure(checker, type, structure);
    } else {
        report_unknown_type(checker, type->token);
    }
    return type;
}

// Can an any hold a value of this type?
static bool fits_in_any(const Type *type) {
    switch (type->kind) {
    case TYPE_INT:
    case TYPE_FLOAT:
    case TYPE_BOOL:
    case TYPE_STRING:
    case TYPE_NIL:
        return true;
    case TYPE_OPTIONAL:
        return fits_in_any(type->element);
    case TYPE_DICTIONARY:
        return type->key->kind == TYPE_ANY; // Only type_any_table.
    default:
        return false;
    }
}

// Checks the type of an expression already analyzed. kind and subject say what
// it is used for: operand of '+', argument of 'f'... Returns false if the type is
// wrong, or unknown because of an error already reported. A T or nil is accepted in
// place of a T?, and an any in place of a simple type or the reverse: we then note the
// conversion to do.
static bool expect_type(Checker *checker, Expression *value, const Type *expected,
                        DiagnosticKind kind, Token subject) {
    if (value->type->kind == TYPE_UNKNOWN || expected->kind == TYPE_UNKNOWN) {
        return false;
    }
    if (expected->kind == TYPE_OPTIONAL &&
        (value->type->kind == TYPE_NIL || same_type(value->type, expected->element))) {
        value->converted = expected;
        return true;
    }
    // To any, or from any with a runtime check.
    if ((expected->kind == TYPE_ANY && fits_in_any(value->type)) ||
        (value->type->kind == TYPE_ANY && fits_in_any(expected))) {
        value->converted = expected;
        return true;
    }
    if (!same_type(value->type, expected)) {
        diagnostic_report_type(error_at(checker, value->token), kind,
                               token_text(subject), expected->name,
                               value->type->name);
        return false;
    }
    return true;
}

// --- Calls ---

static const Type *check_value(Checker *checker, Expression *expression);
static const Type *check_value_as(Checker *checker, Expression *expression,
                                  const Type *expected);

static void report_unknown_function(Checker *checker, Token name) {
    Suggestion suggestion = start_suggestion(name);
    for (const Function *function = next_function(checker, NULL); function != NULL;
         function = next_function(checker, function)) {
        if (function->receiver == NULL) {
            consider_name(&suggestion, function->name);
        }
    }
    for (size_t i = 0; i < builtin_count; i++) {
        consider_name(&suggestion, builtin_names[i].name);
    }
    diagnostic_report_unknown(error_at(checker, name), DIAG_UNKNOWN_FUNCTION,
                              token_text(name), token_text(suggestion.best));
}

// Returns false if the call does not have between minimum and maximum arguments. No use
// comparing the types then: we do not know which argument is missing.
static bool expect_argument_count(Checker *checker, const Expression *call,
                                  int minimum, int maximum) {
    int count = 0;
    for (const Expression *argument = call->arguments; argument != NULL;
         argument = argument->next) {
        count++;
    }
    if (maximum == 0 && call->kind == EXPRESSION_METHOD_CALL) {
        return false; // self is missing: already reported in the method.
    }
    if (call->kind == EXPRESSION_METHOD_CALL) {
        // What is before the colon is not an argument for the author.
        count--;
        minimum--;
        maximum--;
    }
    if (count < minimum || count > maximum) {
        diagnostic_report_argument_count(error_at(checker, call->token),
                                         token_text(call->token), minimum, maximum, count);
        return false;
    }
    return true;
}

static void check_arguments(Checker *checker, Expression *call, const Type *function) {
    int maximum = (int)function->parameter_count;
    int minimum = 0; // Without the last parameters that accept nil, which can be missing.
    for (int i = 0; i < maximum; i++) {
        // An unknown type may be a badly written T?, already reported.
        TypeKind kind = function->parameters[i]->kind;
        if (kind != TYPE_OPTIONAL && kind != TYPE_ANY && kind != TYPE_UNKNOWN) {
            minimum = i + 1;
        }
    }
    if (!expect_argument_count(checker, call, minimum, maximum)) {
        return;
    }

    Expression **argument = &call->arguments;
    for (int i = 0; i < maximum; i++) {
        if (*argument == NULL) {
            // We complete the tree: the code generator thus has no special case.
            *argument = ast_new_expression(EXPRESSION_NIL, call->token);
            (*argument)->type = &type_nil;
        }
        expect_type(checker, *argument, function->parameters[i], DIAG_WRONG_ARGUMENT,
                    call->token);
        argument = &(*argument)->next;
    }
}

static bool is_printable(const Type *type) {
    return type->kind == TYPE_INT || type->kind == TYPE_FLOAT ||
           type->kind == TYPE_BOOL || type->kind == TYPE_STRING ||
           type->kind == TYPE_ANY || type->kind == TYPE_ENUM ||
           type->kind == TYPE_UNKNOWN;
}

// print, int, float, string, error and type all have a single argument. The other provided functions
// are in prelude.azr.
static const Type *check_builtin_call(Checker *checker, const Expression *call) {
    bool valid = expect_argument_count(checker, call, 1, 1);
    Expression *argument = call->arguments;

    switch (call->builtin) {
    case BUILTIN_INT:
        if (valid) {
            expect_type(checker, argument, &type_float, DIAG_WRONG_ARGUMENT, call->token);
        }
        return &type_int;
    case BUILTIN_FLOAT:
        if (valid) {
            expect_type(checker, argument, &type_int, DIAG_WRONG_ARGUMENT, call->token);
        }
        return &type_float;
    case BUILTIN_STRING:
        if (valid &&
            (argument->type->kind == TYPE_STRING || !is_printable(argument->type))) {
            diagnostic_report_type(error_at(checker, argument->token),
                                   DIAG_WRONG_ARGUMENT, token_text(call->token),
                                   "int, float, bool or enum", argument->type->name);
        }
        return &type_string;
    case BUILTIN_PRINT:
        if (valid && !is_printable(argument->type)) {
            diagnostic_report_type(error_at(checker, argument->token),
                                   DIAG_WRONG_ARGUMENT, token_text(call->token),
                                   "int, float, bool, string or enum", argument->type->name);
        }
        break;
    case BUILTIN_ERROR:
        if (valid) {
            expect_type(checker, argument, &type_string, DIAG_WRONG_ARGUMENT, call->token);
        }
        break;
    case BUILTIN_TYPE:
        if (valid) {
            expect_type(checker, argument, &type_any, DIAG_WRONG_ARGUMENT, call->token);
        }
        return &type_string;
    case BUILTIN_NONE:
        break;
    }
    return &type_nothing;
}

// argument is given to the parameter index of function. function is NULL if it is unknown:
// an error is then reported elsewhere, and type_unknown avoids adding one per table.
static void check_argument_values(Checker *checker, Expression *argument,
                                  const Type *function, size_t index) {
    for (; argument != NULL; argument = argument->next) {
        bool is_known = function != NULL && index < function->parameter_count;
        check_value_as(checker, argument,
                       is_known ? function->parameters[index] : &type_unknown);
        index++;
    }
}

static bool finds_function(const Type *type);

static bool finds_function_in(const Field *field) {
    for (; field != NULL; field = field->next) {
        if (finds_function(field->type)) {
            return true;
        }
    }
    return false;
}

// A struct or an enum already searched stays marked: searching it again would give nothing new.
static bool finds_function(const Type *type) {
    if (type->kind != TYPE_STRUCT && type->kind != TYPE_ENUM) {
        return type->kind == TYPE_FUNCTION ||
               (type->element != NULL && finds_function(type->element));
    }
    if (type->structure->is_searched) {
        return false;
    }
    type->structure->is_searched = true;
    for (const Structure *choice = type->structure->cases; choice != NULL;
         choice = choice->next) {
        if (finds_function_in(choice->fields)) {
            return true;
        }
    }
    return finds_function_in(type->structure->fields);
}

// Can a value of this type hold a function, even through a table?
static bool may_hold_function(const Checker *checker, const Type *type) {
    bool found = finds_function(type);
    for (const Module *module = checker->modules; module != NULL; module = module->next) {
        for (Structure *structure = module->structures; structure != NULL;
             structure = structure->next) {
            structure->is_searched = false;
        }
    }
    return found;
}

// While the file locals are computed, a function of the file could read one that does not
// have a value yet. So it must not run: neither directly nor given to another function.
static void check_call_in_global(Checker *checker, const Expression *call) {
    if (!checker->in_global) {
        return;
    }
    bool may_run_file = call->left != NULL ||
                        (call->function != NULL && call->function->module == checker->module &&
                         !ast_is_extern(call->function));
    for (const Expression *argument = call->arguments; argument != NULL;
         argument = argument->next) {
        may_run_file = may_run_file || may_hold_function(checker, argument->type);
    }
    if (may_run_file) {
        diagnostic_report_source(error_at(checker, call->token), DIAG_CALL_IN_GLOBAL,
                                 token_text(call->token));
    }
}

// C receives the address of the code alone: it has no place for captured variables.
static void check_callbacks(Checker *checker, const Expression *call) {
    for (const Expression *argument = call->arguments; argument != NULL;
         argument = argument->next) {
        bool is_code = argument->kind == EXPRESSION_FUNCTION &&
                       (argument->lambda == NULL || argument->lambda->captures == NULL);
        if (argument->type->kind == TYPE_FUNCTION && !is_code) {
            diagnostic_report_source(error_at(checker, argument->token),
                                     DIAG_CALLBACK_CAPTURES, token_text(call->token));
        }
    }
}

// Common end of function and method calls, once function is found.
static const Type *check_function_call(Checker *checker, Expression *call,
                                       Function *function) {
    check_arguments(checker, call, function->type);
    if (ast_is_extern(function) && !function->module->is_library) {
        check_callbacks(checker, call);
    }
    function->is_called = true;
    call->function = function;
    check_call_in_global(checker, call);
    call->type = result_type(function->type);
    return call->type;
}

static void report_unknown_in_module(Checker *checker, const Module *module, Token owner,
                                     Token name) {
    Suggestion suggestion = start_suggestion(name);
    for (const Function *function = module->functions; function != NULL;
         function = function->next) {
        if (function->receiver == NULL && function->is_exported) {
            consider_name(&suggestion, function->name);
        }
    }
    const char *end = name.start + name.length;
    SourceText full_name = {owner.start, (size_t)(end - owner.start)};
    diagnostic_report_unknown(error_at(checker, name), DIAG_UNKNOWN_IN_MODULE, full_name,
                              token_text(suggestion.best));
}

// Function designated by player.create. Returns NULL after reporting an error.
static Function *find_imported_function(Checker *checker, const Expression *name) {
    // The parser only fills module for an imported module.
    const Module *module = find_import(checker, name->module);
    Function *function = find_module_function(module, name->token);
    if (function == NULL) {
        report_unknown_in_module(checker, module, name->module, name->token);
        return NULL;
    }
    if (!function->is_exported) {
        diagnostic_report_source(error_at(checker, name->token), DIAG_PRIVATE,
                                 token_text(name->token));
        return NULL;
    }
    return function;
}

// io, table...: what comes before the dot in a call to a function of Lua.
static bool is_lua_library(Token name) {
    const char *libraries[] = {"io", "table", "string", "math", "os"};
    for (size_t i = 0; i < sizeof(libraries) / sizeof(libraries[0]); i++) {
        if (strlen(libraries[i]) == name.length &&
            memcmp(libraries[i], name.start, name.length) == 0) {
            return true;
        }
    }
    return false;
}

static const Type *field_type(Checker *checker, Expression *access, const Type *owner);
static bool names_enum(const Checker *checker, const Expression *name);
static const Type *check_case_value(Checker *checker, Expression *expression,
                                    const Expression *access);

// Field called like a function: p.on_hit(5). If it does not exist, the author calls a
// method with a dot, or a Lua function like io.read.
static const Type *check_called_field(Checker *checker, Expression *access) {
    const Expression *left = access->left;
    if (left->kind == EXPRESSION_VARIABLE && is_lua_library(left->token) &&
        find_variable(checker, left->token) == NULL) {
        const char *end = access->token.start + access->token.length;
        SourceText name = {left->token.start, (size_t)(end - left->token.start)};
        diagnostic_report_unknown(error_at(checker, left->token), DIAG_LUA_FUNCTION, name,
                                  (SourceText){0});
        return &type_unknown;
    }
    const Type *owner = check_value(checker, access->left);
    bool has_field = owner->kind == TYPE_ANY ||
                     (owner->kind == TYPE_STRUCT &&
                      find_field(owner->structure, access->token) != NULL);
    if (owner->kind != TYPE_UNKNOWN && !has_field) {
        diagnostic_report_source(error_at(checker, access->token), DIAG_CALL_WITH_DOT,
                                 token_text(access->token));
        return &type_unknown;
    }
    access->type = field_type(checker, access, owner);
    return access->type;
}

// Call of a function held by a value: call->left. Or Shape.Circle(2.0), which looks like one.
static const Type *check_value_call(Checker *checker, Expression *call) {
    Expression *callee = call->left;
    if (callee->kind == EXPRESSION_FIELD && names_enum(checker, callee->left)) {
        call->type = check_case_value(checker, call, callee);
        return call->type;
    }
    const Type *type = callee->kind == EXPRESSION_FIELD
                           ? check_called_field(checker, callee)
                           : check_value(checker, callee);
    bool is_function = type->kind == TYPE_FUNCTION;
    check_argument_values(checker, call->arguments, is_function ? type : NULL, 0);
    if (is_function) {
        check_arguments(checker, call, type);
        check_call_in_global(checker, call);
        call->type = result_type(type);
        return call->type;
    }
    if (type->kind != TYPE_UNKNOWN) {
        bool is_optional = type->kind == TYPE_OPTIONAL && type->element->kind == TYPE_FUNCTION;
        diagnostic_report_type(error_at(checker, call->token), DIAG_NOT_A_FUNCTION,
                               token_text(call->token),
                               is_optional ? type->element->name : "function", type->name);
    }
    call->type = &type_unknown;
    return call->type;
}

// Does name(...) call the function held by a variable? A variable hides the functions of
// Azur. It cannot have the name of a function of the file: this error is already reported.
static bool is_variable_call(const Checker *checker, Token name) {
    return find_variable(checker, name) != NULL &&
           find_module_function(checker->module, name) == NULL;
}

// May return TYPE_NOTHING: this is allowed when the call is used as a statement.
static const Type *check_call(Checker *checker, Expression *call) {
    bool is_imported_call = call->module.length > 0;
    if (call->left == NULL && !is_imported_call && is_variable_call(checker, call->token)) {
        call->left = ast_new_expression(EXPRESSION_VARIABLE, call->token);
    }
    if (call->left != NULL) {
        return check_value_call(checker, call);
    }
    Function *function = is_imported_call ? NULL : find_function(checker, call->token);
    // A function of the file hides even print.
    Builtin builtin = is_imported_call || function != NULL ? BUILTIN_NONE
                                                           : find_builtin(call->token);
    call->builtin = builtin;
    if (call->builtin != BUILTIN_NONE) {
        for (Expression *argument = call->arguments; argument != NULL;
             argument = argument->next) {
            check_value(checker, argument);
        }
        call->type = check_builtin_call(checker, call);
        return call->type;
    }
    if (is_imported_call) {
        function = find_imported_function(checker, call);
    }
    check_argument_values(checker, call->arguments,
                          function != NULL ? function->type : NULL, 0);
    if (function == NULL) {
        if (!is_imported_call) {
            report_unknown_function(checker, call->token);
        }
        call->type = &type_unknown;
        return call->type;
    }
    return check_function_call(checker, call, function);
}

// Does another file have this method without exporting it?
static bool has_private_method(const Checker *checker, const Type *receiver, Token name) {
    for (const Module *module = checker->modules; module != checker->module;
         module = module->next) {
        for (const Function *function = module->functions; function != NULL;
             function = function->next) {
            if (function->receiver != NULL && !function->is_exported &&
                same_type(function->receiver, receiver) && same_name(function->name, name)) {
                return true;
            }
        }
    }
    return false;
}

static void report_unknown_method(Checker *checker, Token name, const Type *receiver) {
    if (receiver->kind == TYPE_ANY) {
        diagnostic_report_source(error_at(checker, name), DIAG_UNKNOWN_ANY, token_text(name));
        return;
    }
    if (receiver->kind == TYPE_OPTIONAL &&
        (find_method(checker, receiver->element, name) != NULL ||
         find_generic_method(checker, receiver->element, name) != NULL)) {
        diagnostic_report_type(error_at(checker, name), DIAG_WRONG_RECEIVER,
                               token_text(name), receiver->element->name, receiver->name);
        return;
    }
    if (has_private_method(checker, receiver, name)) {
        diagnostic_report_source(error_at(checker, name), DIAG_PRIVATE, token_text(name));
        return;
    }
    Suggestion suggestion = start_suggestion(name);
    for (const Function *function = next_function(checker, NULL); function != NULL;
         function = next_function(checker, function)) {
        if (function->receiver != NULL && same_type(function->receiver, receiver)) {
            consider_name(&suggestion, function->name);
        }
    }
    for (const Function *generic = next_visible(checker, NULL, true); generic != NULL;
         generic = next_visible(checker, generic, true)) {
        if (generic->receiver->kind == receiver->kind) {
            consider_name(&suggestion, generic->name);
        }
    }
    diagnostic_report_unknown(error_at(checker, name), DIAG_UNKNOWN_METHOD,
                              token_text(name), token_text(suggestion.best));
}

static void check_signature(Checker *checker, Function *function);
static void check_body(Checker *checker, Function *function);

// The method generic for this receiver: {int} for {T}, for example. It then stays in the
// module, where find_method finds it for the next calls. call is the name of the method there.
static Function *create_instance(Checker *checker, Function *generic, const Type *receiver,
                                 Token call) {
    Function *instance = parser_parse_instance(checker->diagnostics, generic,
                                               receiver->element, receiver->key,
                                               checker->types);
    instance->next = generic->next;
    generic->next = instance;

    Checker outer = *checker;
    checker->module = generic->module;
    checker->diagnostics->file = generic->module->file;
    checker->variables = NULL;
    checker->in_global = false;
    checker->loop_depth = 0;
    checker->function = instance;
    if (outer.instance_file == NULL) {
        checker->instance_call = call;
        checker->instance_file = outer.module->file;
    }
    check_signature(checker, instance);
    check_body(checker, instance);
    *checker = outer;
    checker->diagnostics->file = checker->module->file;
    return instance;
}

static Function *find_or_create_method(Checker *checker, const Type *receiver, Token name) {
    if (receiver->kind == TYPE_UNKNOWN) {
        return NULL;
    }
    Function *method = find_method(checker, receiver, name);
    if (method != NULL) {
        return method;
    }
    Function *generic = find_generic_method(checker, receiver, name);
    return generic != NULL ? create_instance(checker, generic, receiver, name) : NULL;
}

// Like check_call, but the function also depends on the type before the colon.
static const Type *check_method_call(Checker *checker, Expression *call) {
    const Type *receiver = check_value(checker, call->arguments);
    Function *method = find_or_create_method(checker, receiver, call->token);
    // Parameter 0, self, matches what is before the colon.
    check_argument_values(checker, call->arguments->next,
                          method != NULL ? method->type : NULL, 1);

    if (method != NULL) {
        return check_function_call(checker, call, method);
    }
    if (receiver->kind != TYPE_UNKNOWN) {
        report_unknown_method(checker, call->token, receiver);
    }
    call->type = &type_unknown;
    return call->type;
}

// --- Tables ---

static void report_unknown_field(Checker *checker, const Structure *structure,
                                 Token name) {
    Suggestion suggestion = start_suggestion(name);
    for (const Field *field = structure->fields; field != NULL; field = field->next) {
        consider_name(&suggestion, field->name);
    }
    diagnostic_report_unknown(error_at(checker, name), DIAG_UNKNOWN_FIELD,
                              token_text(name), token_text(suggestion.best));
}

// Checks a value "field = value" and finds its field.
static void check_entry(Checker *checker, const Structure *structure, Expression *entry) {
    entry->entry_field = find_field(structure, entry->entry_name);
    if (entry->entry_field != NULL) {
        const Type *type = entry->entry_field->type;
        check_value_as(checker, entry, type);
        expect_type(checker, entry, type, DIAG_WRONG_FIELD_VALUE, entry->entry_name);
        return;
    }
    check_value_as(checker, entry, &type_unknown);
    if (entry->entry_name.length == 0) {
        diagnostic_report_source(error_at(checker, entry->token), DIAG_UNNAMED_FIELD,
                                 token_text(structure->name));
    } else {
        report_unknown_field(checker, structure, entry->entry_name);
    }
}

static const Expression *find_entry(const Expression *table, Token name) {
    for (const Expression *entry = table->arguments; entry != NULL; entry = entry->next) {
        if (same_name(entry->entry_name, name)) {
            return entry;
        }
    }
    return NULL;
}

static void check_missing_fields(Checker *checker, const Expression *table,
                                 const Structure *structure) {
    for (const Field *field = structure->fields; field != NULL; field = field->next) {
        if (field->type->kind != TYPE_OPTIONAL && find_entry(table, field->name) == NULL) {
            diagnostic_report_source(error_at(checker, table->token),
                                     DIAG_MISSING_FIELD, token_text(field->name));
        }
    }
}

static void check_struct_table(Checker *checker, const Expression *table,
                               const Structure *structure) {
    bool all_named = true;
    for (Expression *entry = table->arguments; entry != NULL; entry = entry->next) {
        const Expression *first = find_entry(table, entry->entry_name);
        check_entry(checker, structure, entry);
        all_named = all_named && entry->entry_name.length > 0;
        if (entry->entry_name.length > 0 && first != entry) {
            diagnostic_report_duplicate(error_at(checker, entry->entry_name),
                                        DIAG_DUPLICATE_FIELD,
                                        token_text(entry->entry_name),
                                        first->entry_name.line);
        }
    }
    // Without names, all the fields would be missing: the error is already clear.
    if (all_named) {
        check_missing_fields(checker, table, structure);
    }
}

// array is the type of the array. entry and the following values are not checked.
static void check_elements(Checker *checker, const Type *array, Expression *entry) {
    const Token name = {.start = array->name, .length = strlen(array->name)};
    for (; entry != NULL; entry = entry->next) {
        check_value_as(checker, entry, array->element);
        expect_type(checker, entry, array->element, DIAG_WRONG_ELEMENT, name);
        if (entry->entry_name.length > 0) {
            diagnostic_report_source(error_at(checker, entry->entry_name),
                                     DIAG_NAMED_ELEMENT, token_text(entry->entry_name));
        } else if (entry->entry_key != NULL) {
            diagnostic_report_source(error_at(checker, entry->entry_key->token),
                                     DIAG_NAMED_ELEMENT,
                                     token_text(entry->entry_key->token));
        }
    }
}

static void check_key(Checker *checker, const Type *dictionary, Expression *key) {
    const Token name = {.start = dictionary->name, .length = strlen(dictionary->name)};
    check_value(checker, key);
    expect_type(checker, key, dictionary->key, DIAG_WRONG_KEY, name);
}

// As in Lua, name = value has the string "name" as its key.
static void check_dictionary_entries(Checker *checker, const Type *dictionary,
                                     Expression *entry) {
    const Token name = {.start = dictionary->name, .length = strlen(dictionary->name)};
    for (; entry != NULL; entry = entry->next) {
        if (entry->entry_key != NULL) {
            check_key(checker, dictionary, entry->entry_key);
        } else if (entry->entry_name.length == 0) {
            diagnostic_report_source(error_at(checker, entry->token), DIAG_ENTRY_WITHOUT_KEY,
                                     type_text(dictionary));
        } else if (dictionary->key->kind != TYPE_STRING) {
            diagnostic_report_type(error_at(checker, entry->entry_name), DIAG_WRONG_KEY,
                                   type_text(dictionary), dictionary->key->name, "string");
        }
        check_value_as(checker, entry, dictionary->element);
        expect_type(checker, entry, dictionary->element, DIAG_WRONG_ELEMENT, name);
    }
}

// Infers the type of an array from its first value.
static const Type *infer_array(Checker *checker, const Expression *table) {
    Expression *first = table->arguments;
    const Type *element = check_value(checker, first);
    if (element->kind == TYPE_NIL || element->kind == TYPE_OPTIONAL) {
        diagnostic_report_source(error_at(checker, first->token),
                                 DIAG_ARRAY_OF_OPTIONAL, token_text(first->token));
        element = &type_unknown;
    }
    // element is already resolved: nobody will modify it despite the conversion.
    Type *array = types_new_array(checker->types, (Type *)element, table->token);
    check_elements(checker, array, first->next);
    return element->kind == TYPE_UNKNOWN ? &type_unknown : array;
}

// Key of an any table: a string, an int, or an any checked at runtime.
static void check_any_key(Checker *checker, Expression *key, bool accepts_any) {
    TypeKind kind = check_value(checker, key)->kind;
    if (kind != TYPE_STRING && kind != TYPE_INT && kind != TYPE_UNKNOWN &&
        (kind != TYPE_ANY || !accepts_any)) {
        diagnostic_report_type(error_at(checker, key->token), DIAG_WRONG_KEY,
                               type_text(&type_any), "string or int", key->type->name);
    }
}

// Table written where an any is expected. A value without a key gets 1, then 2...
static void check_any_table(Checker *checker, Expression *entry) {
    const Token name = {.start = type_any.name, .length = strlen(type_any.name)};
    for (; entry != NULL; entry = entry->next) {
        if (entry->entry_key != NULL) {
            check_any_key(checker, entry->entry_key, false);
        }
        check_value_as(checker, entry, &type_any);
        expect_type(checker, entry, &type_any, DIAG_WRONG_ELEMENT, name);
    }
}

// A table alone does not always tell its type: it is expected, the type of the place
// where it goes, that gives it. NULL if unknown.
static const Type *check_table(Checker *checker, const Expression *table,
                               const Type *expected) {
    if (expected != NULL && expected->kind == TYPE_OPTIONAL) {
        expected = expected->element;
    }
    if (expected != NULL && expected->kind == TYPE_STRUCT) {
        check_struct_table(checker, table, expected->structure);
        return expected;
    }
    if (expected != NULL && expected->kind == TYPE_ARRAY) {
        check_elements(checker, expected, table->arguments);
        return expected;
    }
    if (expected != NULL && expected->kind == TYPE_ANY) {
        check_any_table(checker, table->arguments);
        return &type_any_table;
    }
    if (expected != NULL && expected->kind == TYPE_DICTIONARY) {
        check_dictionary_entries(checker, expected, table->arguments);
        return expected;
    }
    if (expected == NULL && table->arguments != NULL &&
        table->arguments->entry_name.length == 0 && table->arguments->entry_key == NULL) {
        return infer_array(checker, table);
    }

    for (Expression *entry = table->arguments; entry != NULL; entry = entry->next) {
        check_value(checker, entry);
    }
    if (expected == NULL) {
        diagnostic_report_source(error_at(checker, table->token),
                                 DIAG_TABLE_WITHOUT_TYPE, token_text(table->token));
    } else if (expected->kind != TYPE_UNKNOWN) {
        diagnostic_report_source(error_at(checker, table->token),
                                 DIAG_UNEXPECTED_TABLE, type_text(expected));
    }
    return &type_unknown;
}

// x.name or x[key], where x is an any: it must hold a table at runtime.
static const Type *use_any_as_table(const Expression *access) {
    access->left->converted = &type_any_table;
    return &type_any;
}

// owner is the type of access->left, already checked.
static const Type *field_type(Checker *checker, Expression *access, const Type *owner) {
    if (owner->kind == TYPE_ANY) {
        return use_any_as_table(access);
    }
    if (owner->kind == TYPE_UNKNOWN) {
        return &type_unknown;
    }
    if (owner->kind == TYPE_DICTIONARY && owner->key->kind == TYPE_STRING) {
        diagnostic_report_source(error_at(checker, access->token), DIAG_DICTIONARY_FIELD,
                                 token_text(access->token));
        return &type_unknown;
    }
    if (owner->kind != TYPE_STRUCT) {
        // For a Player?, naming Player makes it clear that nil must be tested.
        bool is_optional_struct =
            owner->kind == TYPE_OPTIONAL && owner->element->kind == TYPE_STRUCT;
        diagnostic_report_type(error_at(checker, access->token), DIAG_WRONG_FIELD_OWNER,
                               token_text(access->token),
                               is_optional_struct ? owner->element->name : "struct",
                               owner->name);
        return &type_unknown;
    }
    access->field = find_field(owner->structure, access->token);
    if (access->field == NULL) {
        report_unknown_field(checker, owner->structure, access->token);
        return &type_unknown;
    }
    return access->field->type;
}

// --- Enums ---

// What name.something designates by name, if it is not a variable. NULL if it is nothing.
static Structure *find_named_structure(const Checker *checker, const Expression *name) {
    if (name->kind != EXPRESSION_VARIABLE) {
        return NULL;
    }
    if (name->module.length > 0) {
        return find_structure(find_import(checker, name->module), name->token);
    }
    return find_variable(checker, name->token) == NULL
               ? find_structure(checker->module, name->token)
               : NULL;
}

// Is it the Shape of Shape.Circle?
static bool names_enum(const Checker *checker, const Expression *name) {
    const Structure *structure = find_named_structure(checker, name);
    return structure != NULL && types_enum_of(structure) != NULL;
}

static unsigned count_fields(const Structure *structure) {
    unsigned count = 0;
    for (const Field *field = structure->fields; field != NULL; field = field->next) {
        count++;
    }
    return count;
}

static void report_unknown_case(Checker *checker, const Structure *enumeration, Token name) {
    Suggestion suggestion = start_suggestion(name);
    for (const Structure *choice = enumeration->cases; choice != NULL; choice = choice->next) {
        consider_name(&suggestion, choice->name);
    }
    diagnostic_report_unknown(error_at(checker, name), DIAG_UNKNOWN_CASE, token_text(name),
                              token_text(suggestion.best));
}

// name is where the case is written, with actual values.
static bool expect_case_values(Checker *checker, Token name, const Structure *choice,
                               unsigned actual) {
    unsigned expected = count_fields(choice);
    if (actual == expected) {
        return true;
    }
    Text names = {0};
    text_add_string(&names, "");
    for (const Field *field = choice->fields; field != NULL; field = field->next) {
        text_add(&names, field->name.start, field->name.length);
        text_add_string(&names, field->next != NULL ? ", " : "");
    }
    diagnostic_report_case_values(error_at(checker, name), token_text(name), names.bytes,
                                  (int)expected, (int)actual);
    free(names.bytes);
    return false;
}

// The values between the parentheses of Shape.Circle(2.0).
static void check_case_arguments(Checker *checker, const Expression *expression,
                                 const Structure *choice) {
    unsigned count = 0;
    const Field *field = choice->fields;
    for (Expression *value = expression->arguments; value != NULL; value = value->next) {
        check_value_as(checker, value, field != NULL ? field->type : &type_unknown);
        field = field != NULL ? field->next : NULL;
        count++;
    }
    if (!expect_case_values(checker, expression->token, choice, count)) {
        return;
    }
    field = choice->fields;
    for (Expression *value = expression->arguments; value != NULL; value = value->next) {
        expect_type(checker, value, field->type, DIAG_WRONG_ARGUMENT, expression->token);
        field = field->next;
    }
}

// Shape.Empty, or Shape.Circle(2.0): access is then the Shape.Circle before the parentheses.
// Otherwise it is expression itself.
static const Type *check_case_value(Checker *checker, Expression *expression,
                                    const Expression *access) {
    Expression *name = access->left;
    notice_cursor(checker, name->token);
    name->structure = find_named_structure(checker, name);
    const Structure *enumeration = types_enum_of(name->structure);
    if (name->module.length > 0 && !name->structure->is_exported) {
        diagnostic_report_source(error_at(checker, name->token), DIAG_PRIVATE,
                                 token_text(name->token));
    }
    Structure *choice = find_case(enumeration, access->token);
    if (choice == NULL) {
        check_argument_values(checker, expression->arguments, NULL, 0);
        report_unknown_case(checker, enumeration, access->token);
        return &type_unknown;
    }
    bool has_parentheses = expression != access;
    expression->kind = EXPRESSION_CASE;
    expression->structure = choice;
    if (has_parentheses && choice->fields == NULL && expression->arguments == NULL) {
        diagnostic_report_source(error_at(checker, access->token), DIAG_CASE_PARENTHESES,
                                 token_text(access->token));
    }
    check_case_arguments(checker, expression, choice);
    return enumeration->type;
}

static const Type *check_field(Checker *checker, Expression *access) {
    if (names_enum(checker, access->left)) {
        return check_case_value(checker, access, access);
    }
    return field_type(checker, access, check_value(checker, access->left));
}

static const Type *check_index(Checker *checker, const Expression *access) {
    const Type *owner = check_value(checker, access->left);
    if (owner->kind == TYPE_ANY) {
        check_any_key(checker, access->right, true);
        return use_any_as_table(access);
    }
    if (owner->kind == TYPE_DICTIONARY) {
        check_key(checker, owner, access->right);
        if (owner->element->kind == TYPE_ANY) {
            return owner->element; // May already be nil.
        }
        // A key may be absent. element is already resolved: nobody will modify it.
        return types_new_optional(checker->types, owner->element, access->token);
    }
    check_value(checker, access->right);
    if (owner->kind == TYPE_ARRAY) {
        expect_type(checker, access->right, &type_int, DIAG_WRONG_INDEX, access->token);
        return owner->element;
    }
    if (owner->kind != TYPE_UNKNOWN) {
        // Same idea as in check_field.
        bool is_optional_table =
            owner->kind == TYPE_OPTIONAL && (owner->element->kind == TYPE_ARRAY ||
                                             owner->element->kind == TYPE_DICTIONARY);
        diagnostic_report_type(error_at(checker, access->token), DIAG_WRONG_INDEXED,
                               token_text(access->token),
                               is_optional_table ? owner->element->name
                                                 : "array or dictionary",
                               owner->name);
    }
    return &type_unknown;
}

// --- Expressions ---
// The *_result functions assume the operands are already analyzed.

// Type expected by an operation on numbers: float if type is, otherwise int.
static const Type *number_type(const Type *type) {
    return type->kind == TYPE_FLOAT ? &type_float : &type_int;
}

static const Type *unary_result(Checker *checker, const Expression *unary) {
    if (unary->token.kind == TOKEN_HASH) {
        TypeKind measured = unary->right->type->kind;
        if (measured != TYPE_STRING && measured != TYPE_ARRAY &&
            measured != TYPE_DICTIONARY && measured != TYPE_ANY &&
            measured != TYPE_UNKNOWN) {
            diagnostic_report_type(error_at(checker, unary->right->token),
                                   DIAG_WRONG_OPERAND, token_text(unary->token),
                                   "string, array or dictionary", unary->right->type->name);
        }
        return &type_int;
    }
    if (unary->token.kind == TOKEN_MINUS && unary->right->type->kind == TYPE_ANY) {
        diagnostic_report_source(error_at(checker, unary->token), DIAG_UNKNOWN_ANY,
                                 token_text(unary->token));
        return &type_unknown;
    }
    const Type *type = unary->token.kind == TOKEN_NOT ? &type_bool
                                               : number_type(unary->right->type);
    bool valid = expect_type(checker, unary->right, type, DIAG_WRONG_OPERAND,
                             unary->token);
    return valid ? type : &type_unknown;
}

// Both sides must have the type operand. Then returns result.
static const Type *expect_operands(Checker *checker, const Expression *binary,
                            const Type *operand, const Type *result) {
    // Two separate calls, to report both sides if they are wrong.
    bool left_valid = expect_type(checker, binary->left, operand,
                                  DIAG_WRONG_OPERAND, binary->token);
    bool right_valid = expect_type(checker, binary->right, operand,
                                   DIAG_WRONG_OPERAND, binary->token);
    return left_valid && right_valid ? result : &type_unknown;
}

// x == nil or x ~= nil. compared is the side that is not written nil.
static const Type *nil_comparison_result(Checker *checker, const Expression *binary,
                                         Expression *compared) {
    // Testing the same variable twice is useless, but not an error: we forget
    // here that we already know it is different from nil.
    if (compared->kind == EXPRESSION_VARIABLE && compared->variable != NULL) {
        compared->type = compared->variable->type;
    }
    if (compared->type->kind == TYPE_UNKNOWN) {
        return &type_unknown;
    }
    if (compared->type->kind != TYPE_OPTIONAL && compared->type->kind != TYPE_ANY) {
        diagnostic_report_type(error_at(checker, compared->token), DIAG_WRONG_OPERAND,
                               token_text(binary->token), "type with '?'",
                               compared->type->name);
        return &type_unknown;
    }
    return &type_bool;
}

static bool is_enum_with_values(const Type *type) {
    type = type->kind == TYPE_OPTIONAL ? type->element : type;
    return type->kind == TYPE_ENUM && types_carries_values(type->structure);
}

// In a method like find, provided by Azur, the author only knows the call.
static void report_enum_equality(Checker *checker, Token operator, const Type *type) {
    const char *file = checker->diagnostics->file;
    bool is_instance = checker->instance_file != NULL;
    if (is_instance) {
        checker->diagnostics->file = checker->instance_file;
    }
    diagnostic_report_source(error_at(checker, is_instance ? checker->instance_call : operator),
                             DIAG_ENUM_EQUALITY, type_text(type));
    checker->diagnostics->file = file;
}

// Any type, but the same on both sides, or a T? and a T: the T is then converted to a T?.
// Two T? can only be compared to nil.
static const Type *equality_result(Checker *checker, const Expression *binary) {
    if (binary->right->kind == EXPRESSION_NIL) {
        return nil_comparison_result(checker, binary, binary->left);
    }
    if (binary->left->kind == EXPRESSION_NIL) {
        return nil_comparison_result(checker, binary, binary->right);
    }
    const Type *left = binary->left->type;
    const Type *right = binary->right->type;
    if (is_enum_with_values(left) || is_enum_with_values(right)) {
        report_enum_equality(checker, binary->token, is_enum_with_values(left) ? left : right);
        return &type_unknown;
    }
    if (left->kind == TYPE_ANY || right->kind == TYPE_ANY) {
        return expect_operands(checker, binary, &type_any, &type_bool);
    }
    if (left->kind == TYPE_OPTIONAL && right->kind == TYPE_OPTIONAL) {
        return expect_operands(checker, binary, left->element, &type_bool);
    }
    return expect_operands(checker, binary, right->kind == TYPE_OPTIONAL ? right : left,
                           &type_bool);
}

// Between two any, + can involve ints or floats: the type of the result is unknown.
static bool has_unknown_numbers(const Expression *binary) {
    switch (binary->token.kind) {
    case TOKEN_PLUS:
    case TOKEN_MINUS:
    case TOKEN_STAR:
    case TOKEN_SLASH:
    case TOKEN_LESS:
    case TOKEN_LESS_EQUAL:
    case TOKEN_GREATER:
    case TOKEN_GREATER_EQUAL:
        return binary->left->type->kind == TYPE_ANY && binary->right->type->kind == TYPE_ANY;
    default:
        return false;
    }
}

static const Type *binary_result(Checker *checker, const Expression *binary) {
    if (has_unknown_numbers(binary)) {
        diagnostic_report_source(error_at(checker, binary->token), DIAG_UNKNOWN_ANY,
                                 token_text(binary->token));
        return &type_unknown;
    }
    // The left side decides the expected type, unless it is not a number.
    TypeKind left = binary->left->type->kind;
    bool left_is_number = left == TYPE_INT || left == TYPE_FLOAT;
    const Type *number = number_type(left_is_number ? binary->left->type : binary->right->type);

    switch (binary->token.kind) {
    case TOKEN_PLUS:
    case TOKEN_MINUS:
    case TOKEN_STAR:
        return expect_operands(checker, binary, number, number);
    case TOKEN_SLASH:
        return expect_operands(checker, binary, number, &type_float);
    case TOKEN_SLASH_SLASH:
    case TOKEN_PERCENT:
        return expect_operands(checker, binary, &type_int, &type_int);
    case TOKEN_LESS:
    case TOKEN_LESS_EQUAL:
    case TOKEN_GREATER:
    case TOKEN_GREATER_EQUAL:
        return expect_operands(checker, binary, left == TYPE_STRING ? &type_string : number,
                               &type_bool);
    case TOKEN_DOT_DOT:
        return expect_operands(checker, binary, &type_string, &type_string);
    case TOKEN_AND:
    case TOKEN_OR:
        return expect_operands(checker, binary, &type_bool, &type_bool);
    case TOKEN_EQUAL_EQUAL:
    case TOKEN_NOT_EQUAL:
        return equality_result(checker, binary);
    default:
        return &type_unknown;
    }
}

// Opposite comparison, or TOKEN_ERROR if kind is not a comparison.
static TokenKind opposite_comparison(TokenKind kind) {
    switch (kind) {
    case TOKEN_EQUAL_EQUAL:   return TOKEN_NOT_EQUAL;
    case TOKEN_NOT_EQUAL:     return TOKEN_EQUAL_EQUAL;
    case TOKEN_LESS:          return TOKEN_GREATER_EQUAL;
    case TOKEN_LESS_EQUAL:    return TOKEN_GREATER;
    case TOKEN_GREATER:       return TOKEN_LESS_EQUAL;
    case TOKEN_GREATER_EQUAL: return TOKEN_LESS;
    default:                  return TOKEN_ERROR;
    }
}

// Is one a T? and the other a T? Not if left is a bool: (not a) == b then makes sense.
static bool is_optional_with_value(const Type *left, const Type *right) {
    const Type *optional = left->kind == TYPE_OPTIONAL ? left : right;
    const Type *value = optional == left ? right : left;
    return optional->kind == TYPE_OPTIONAL && left->kind != TYPE_BOOL &&
           same_type(optional->element, value);
}

// not a == b reads as (not a) == b. When a == b makes sense, the author surely wanted to negate
// the comparison: we tell them so, rather than "expected bool".
static const Type *check_comparison_after_not(Checker *checker, Expression *binary) {
    Expression *negation = binary->left;
    Expression *left = negation->right;
    const Type *left_type = check_value(checker, left);
    const Type *right_type = check_value(checker, binary->right);

    TokenKind comparison = binary->token.kind;
    bool is_equality = comparison == TOKEN_EQUAL_EQUAL || comparison == TOKEN_NOT_EQUAL;
    bool comparable = left_type->kind == TYPE_INT || left_type->kind == TYPE_FLOAT ||
                      left_type->kind == TYPE_STRING;
    bool compares_any = is_equality && left_type->kind == TYPE_ANY;
    bool tests_nil = is_equality && left_type->kind == TYPE_OPTIONAL &&
                     right_type->kind == TYPE_NIL;
    bool tests_value = is_equality && is_optional_with_value(left_type, right_type);
    if (tests_nil || tests_value || compares_any ||
        (same_type(left_type, right_type) && comparable)) {
        const char *opposite = token_kind_name(opposite_comparison(comparison));
        // With NaN, every ordering comparison is false: not (a < b) is true but
        // a >= b is not. Only == and ~= stay opposite for floats.
        if (left_type->kind == TYPE_FLOAT && !is_equality) {
            opposite = NULL;
        }
        diagnostic_report_misplaced_not(error_at(checker, negation->token), left,
                                        token_kind_name(comparison), opposite,
                                        binary->right);
        return &type_unknown;
    }
    negation->type = unary_result(checker, negation);
    return binary_result(checker, binary);
}

// x or value, where x can be nil: gives value if x is nil. For an any, also if x is false,
// as in Lua. A bool? is refused by the usual rule: true or false could both be expected.
static bool has_default(const Expression *binary) {
    const Type *left = binary->left->type;
    return binary->token.kind == TOKEN_OR &&
           (left->kind == TYPE_ANY ||
            (left->kind == TYPE_OPTIONAL && left->element->kind != TYPE_BOOL));
}

// Here we forget that a variable is already known to be different from nil: a useless default
// value is not an error.
static void forget_not_nil(Expression *left) {
    if (left->kind == EXPRESSION_VARIABLE && left->variable != NULL &&
        left->variable->type->kind == TYPE_OPTIONAL &&
        left->variable->type->element->kind != TYPE_BOOL) {
        left->type = left->variable->type;
    }
}

// The type is that of value. An x of type any must then hold it: this is checked at runtime.
static const Type *check_default(Checker *checker, Expression *binary) {
    const Type *left = binary->left->type;
    const Type *wanted = left->kind == TYPE_ANY ? left : left->element;
    const Type *type = check_value_as(checker, binary->right, wanted);
    if (left->kind == TYPE_ANY) {
        bool is_simple = type->kind != TYPE_NIL && type->kind != TYPE_OPTIONAL &&
                         type->kind != TYPE_DICTIONARY && fits_in_any(type);
        if (is_simple) {
            return type;
        }
    } else if (same_type(type, left)) {
        return left; // Two T?: the result can still be nil.
    }
    bool valid = expect_type(checker, binary->right, wanted, DIAG_WRONG_OPERAND, binary->token);
    return valid ? wanted : &type_unknown;
}

static const Type *check_binary(Checker *checker, Expression *binary) {
    bool is_comparison = opposite_comparison(binary->token.kind) != TOKEN_ERROR;
    bool starts_with_not = binary->left->kind == EXPRESSION_UNARY &&
                           binary->left->token.kind == TOKEN_NOT;

    if (is_comparison && starts_with_not) {
        return check_comparison_after_not(checker, binary);
    }
    check_value(checker, binary->left);
    if (binary->token.kind == TOKEN_OR) {
        forget_not_nil(binary->left);
    }
    if (has_default(binary)) {
        return check_default(checker, binary);
    }
    if (binary->token.kind == TOKEN_OR && binary->left->type->kind == TYPE_OPTIONAL) {
        check_value(checker, binary->right);
        diagnostic_report_source(error_at(checker, binary->token), DIAG_BOOL_DEFAULT,
                                 token_text(binary->token));
        return &type_unknown;
    }
    if (binary->token.kind == TOKEN_AND || binary->token.kind == TOKEN_OR) {
        // The right side is only computed if the left is true (and) or false (or).
        bool *before = save_not_nil(checker);
        learn_from(binary->left, binary->token.kind == TOKEN_AND);
        check_value(checker, binary->right);
        restore_not_nil(checker, before);
    } else {
        check_value(checker, binary->right);
    }
    return binary_result(checker, binary);
}

// Each value of the text is written as print would do.
static const Type *check_text(Checker *checker, const Expression *text) {
    for (Expression *piece = text->arguments; piece != NULL; piece = piece->next) {
        const Type *type = check_value(checker, piece);
        if (!is_printable(type)) {
            diagnostic_report_type(error_at(checker, piece->token), DIAG_WRONG_TEXT_VALUE,
                                   token_text(piece->token),
                                   "int, float, bool, string, enum or any", type->name);
        }
    }
    return &type_string;
}

// Name of a function used as a value: names:sort(is_before).
static const Type *check_function_name_value(Checker *checker, Expression *expression,
                                             Function *function) {
    if (ast_is_extern(function)) {
        diagnostic_report_source(error_at(checker, expression->token), DIAG_FUNCTION_VALUE,
                                 token_text(expression->token));
        return &type_unknown;
    }
    expression->kind = EXPRESSION_FUNCTION;
    expression->function = function;
    function->is_called = true;
    return function->type;
}

static const Type *check_variable(Checker *checker, Expression *expression) {
    Token name = expression->token;
    if (expression->module.length > 0) {
        Function *function = find_imported_function(checker, expression);
        return function != NULL ? check_function_name_value(checker, expression, function)
                                : &type_unknown;
    }
    Variable *variable = find_variable(checker, name);
    if (variable != NULL) {
        expression->variable = capture_variable(checker->function, variable);
        return variable->is_not_nil ? variable->type->element : variable->type;
    }
    Function *function = find_function(checker, name);
    if (function != NULL) {
        return check_function_name_value(checker, expression, function);
    }
    if (find_builtin(name) != BUILTIN_NONE) {
        diagnostic_report_source(error_at(checker, name), DIAG_FUNCTION_VALUE,
                                 token_text(name));
    } else {
        report_unknown_variable(checker, name);
    }
    return &type_unknown;
}

// --- Anonymous functions ---

// Gives a type to the parameters and to the result that the author did not write, from
// the place where the function goes: wanted, or NULL if unknown. After an error reported
// elsewhere (is_faulty), nothing is reported.
static void complete_signature(Checker *checker, Function *lambda, const Type *wanted,
                               bool is_faulty) {
    size_t index = 0;
    for (Parameter *parameter = lambda->parameters; parameter != NULL;
         parameter = parameter->next) {
        if (parameter->type != NULL) {
            resolve_type(checker, parameter->type);
        } else if (wanted != NULL && index < wanted->parameter_count) {
            parameter->type = wanted->parameters[index];
        } else {
            if (!is_faulty) {
                diagnostic_report_source(error_at(checker, parameter->name),
                                         DIAG_UNKNOWN_PARAMETER_TYPE,
                                         token_text(parameter->name));
            }
            parameter->type = (Type *)&type_unknown;
        }
        parameter->variable.type = parameter->type;
        index++;
    }
    if (lambda->return_type != NULL) {
        resolve_type(checker, lambda->return_type);
    } else if (wanted != NULL) {
        lambda->return_type = wanted->element;
    } else if (is_faulty) {
        lambda->return_type = (Type *)&type_unknown;
    } else {
        // A local function can call itself: its type must be known before its body.
        lambda->guesses_result = !ast_has_local_name(lambda);
    }
}

// The body is checked where it is written: it sees the variables around it. A local function
// also sees itself. It is not a capture: a function that holds itself would never be freed.
static void check_lambda_body(Checker *checker, Function *lambda) {
    bool *before = save_not_nil(checker);
    Checker outer = *checker;
    lambda->outer = checker->function;
    checker->function = lambda;
    checker->in_global = false;
    checker->loop_depth = 0;
    enter_block(checker);
    if (ast_has_local_name(lambda)) {
        lambda->self.is_function = true;
        declare_variable(checker, &lambda->self, lambda->name, lambda->type);
    }
    check_body(checker, lambda);
    leave_block(checker);
    *checker = outer;
    restore_not_nil(checker, before);
}

static const Type *check_lambda(Checker *checker, const Expression *expression,
                                const Type *expected) {
    Function *lambda = expression->lambda;
    if (expected != NULL && expected->kind == TYPE_OPTIONAL) {
        expected = expected->element;
    }
    bool is_function = expected != NULL && expected->kind == TYPE_FUNCTION;
    complete_signature(checker, lambda, is_function ? expected : NULL,
                       expected != NULL && expected->kind == TYPE_UNKNOWN);
    lambda->type = function_type(checker, lambda);
    check_lambda_body(checker, lambda);
    lambda->type = function_type(checker, lambda); // Its result may have been guessed.
    return lambda->type;
}

static const Type *check_value(Checker *checker, Expression *expression) {
    return check_value_as(checker, expression, NULL);
}

// Checks an expression whose value is used, and notes its type. expected is
// the wanted type, or NULL: it is only used to understand a table. The caller must
// still call expect_type.
static const Type *check_value_as(Checker *checker, Expression *expression,
                                  const Type *expected) {
    const Type *type = &type_unknown;
    notice_cursor(checker, expression->token);

    switch (expression->kind) {
    case EXPRESSION_INTEGER:
        type = &type_int;
        break;
    case EXPRESSION_FLOAT:
        type = &type_float;
        break;
    case EXPRESSION_STRING:
        type = &type_string;
        break;
    case EXPRESSION_TEXT:
        type = check_text(checker, expression);
        break;
    case EXPRESSION_FUNCTION:
        type = check_lambda(checker, expression, expected);
        break;
    case EXPRESSION_OLD_VALUE:
        type = expression->place->type; // Checked just before the value.
        break;
    case EXPRESSION_BOOLEAN:
        type = &type_bool;
        break;
    case EXPRESSION_NIL:
        type = &type_nil;
        break;
    case EXPRESSION_VARIABLE:
        type = check_variable(checker, expression);
        break;
    case EXPRESSION_UNARY:
        check_value(checker, expression->right);
        type = unary_result(checker, expression);
        break;
    case EXPRESSION_BINARY:
        type = check_binary(checker, expression);
        break;
    case EXPRESSION_CALL:
        type = check_call(checker, expression);
        break;
    case EXPRESSION_METHOD_CALL:
        type = check_method_call(checker, expression);
        break;
    case EXPRESSION_TABLE:
        type = check_table(checker, expression, expected);
        break;
    case EXPRESSION_FIELD:
        type = check_field(checker, expression);
        break;
    case EXPRESSION_INDEX:
        type = check_index(checker, expression);
        break;
    case EXPRESSION_CASE: // Only given by check_case_value.
    case EXPRESSION_MISSING:
        break;
    }

    if (type->kind == TYPE_NOTHING) {
        diagnostic_report_source(error_at(checker, expression->token),
                                 DIAG_NO_RESULT, token_text(expression->token));
        type = &type_unknown;
    }
    expression->type = type;
    return type;
}

// --- Statements ---

static void check_block(Checker *checker, Statement *statement);

static void check_local(Checker *checker, Statement *statement) {
    const Type *type = NULL;
    if (statement->type != NULL) {
        type = resolve_type(checker, statement->type);
    }
    // The value before the declaration: in local x = x + 1, the second x is the old one.
    const Type *value_type = check_value_as(checker, statement->value, type);
    if (type != NULL) {
        expect_type(checker, statement->value, type, DIAG_WRONG_VALUE, statement->token);
    } else {
        type = value_type;
    }
    if (type->kind == TYPE_NIL) {
        diagnostic_report_source(error_at(checker, statement->token),
                                 DIAG_NIL_WITHOUT_TYPE, token_text(statement->token));
        type = &type_unknown;
    }
    check_variable_name(checker, statement->token);
    const Function *lambda = statement->value->lambda;
    statement->variable.is_function = lambda != NULL && ast_has_local_name(lambda);
    declare_variable(checker, &statement->variable, statement->token, type);
    learn_value(&statement->variable, statement->value);
}

// Declares a pcall variable, if the author named it.
static void declare_pcall_variable(Checker *checker, Variable *variable, const Type *type) {
    if (variable->name.length > 0) {
        check_variable_name(checker, variable->name);
        declare_variable(checker, variable, variable->name, type);
    }
}

// The T? that holds the result of a pcall.
static const Type *pcall_result_type(Checker *checker, const Expression *call) {
    const Type *type = call->type;
    if (type->kind == TYPE_OPTIONAL || type->kind == TYPE_ANY || type->kind == TYPE_UNKNOWN) {
        return type;
    }
    // type is already resolved: nobody will modify it despite the conversion.
    return types_new_optional(checker->types, (Type *)type, call->token);
}

// local ok, result, message = pcall(f, x), or local ok, message = pcall(f, x) if f
// returns nothing.
static void check_pcall(Checker *checker, Statement *statement) {
    checker->program->has_pcall = true;
    Expression *call = statement->value;
    Variable *ok = &statement->variable;
    Variable *result = &statement->pcall_result;
    Variable *message = &statement->pcall_message;

    const Type *type = check_call(checker, call);
    if (call->builtin != BUILTIN_NONE || call->kind == EXPRESSION_CASE ||
        (call->function != NULL && ast_is_extern(call->function))) {
        diagnostic_report_source(error_at(checker, call->token), DIAG_PCALL_FUNCTION,
                                 token_text(call->token));
        type = &type_unknown;
    }
    if (type->kind == TYPE_NOTHING) {
        if (message->name.length > 0) {
            diagnostic_report_source(error_at(checker, message->name),
                                     DIAG_PCALL_NO_RESULT, token_text(call->token));
        } else {
            message->name = result->name;
            result->name = (Token){0};
        }
    }

    declare_pcall_variable(checker, ok, &type_bool);
    bool has_result = type->kind != TYPE_NOTHING && result->name.length > 0;
    if (has_result) {
        declare_pcall_variable(checker, result, pcall_result_type(checker, call));
    }
    declare_pcall_variable(checker, message, &type_optional_string);
    if (has_result && result->type != type) { // A T? can stay nil.
        ok->not_nil_if_true = result;
    }
    ok->not_nil_if_false = message->name.length > 0 ? message : NULL;
}

// A field, an array element or a dictionary key.
static void check_assign_inside(Checker *checker, Statement *statement) {
    Expression *place = statement->place;
    const Type *type = check_value(checker, place);
    check_value_as(checker, statement->value, type);
    if (place->kind == EXPRESSION_CASE) {
        diagnostic_report_source(error_at(checker, place->token), DIAG_CASE_ASSIGNED,
                                 token_text(place->token));
        return;
    }
    if (place->kind == EXPRESSION_FIELD) {
        expect_type(checker, statement->value, type, DIAG_WRONG_FIELD_VALUE, place->token);
    } else if (statement->value->kind != EXPRESSION_NIL && type->kind != TYPE_UNKNOWN) {
        // nil is allowed: t[#t] = nil removes the last element, d[k] = nil removes k.
        const Type *table = ast_value_type(place->left);
        expect_type(checker, statement->value, table->element, DIAG_WRONG_ELEMENT,
                    (Token){.start = table->name, .length = strlen(table->name)});
    }
}

static void check_assign_variable(Checker *checker, Statement *statement) {
    Variable *variable = find_variable(checker, statement->token);
    check_value_as(checker, statement->value,
                   variable != NULL ? variable->type : &type_unknown);

    if (variable == NULL) {
        if (statement->operator.kind == TOKEN_ASSIGN) { // Otherwise already reported.
            report_unknown_variable(checker, statement->token);
        }
        // Probably a forgotten local: we declare the variable, so as not to
        // report each of its following uses. Not for a name alone, being written in an editor.
        if (statement->value->kind != EXPRESSION_MISSING) {
            declare_variable(checker, &statement->variable, statement->token,
                             &type_unknown);
        }
        return;
    }
    statement->place->variable = capture_variable(checker->function, variable);
    variable->is_assigned = true;
    if (variable->is_counter || variable->is_function) {
        diagnostic_report_source(error_at(checker, statement->token),
                                 variable->is_function ? DIAG_FUNCTION_ASSIGNED
                                                       : DIAG_COUNTER_ASSIGNED,
                                 token_text(statement->token));
        return;
    }
    expect_type(checker, statement->value, variable->type, DIAG_WRONG_VALUE,
                statement->token);
    forget_pcall(checker, variable);
    learn_value(variable, statement->value);
}

static void check_condition(Checker *checker, Statement *statement) {
    check_value(checker, statement->value);
    expect_type(checker, statement->value, &type_bool, DIAG_WRONG_CONDITION,
                statement->token);
}

static bool calls_error(const Statement *statement) {
    return statement->kind == STATEMENT_CALL && statement->value->builtin == BUILTIN_ERROR;
}

// Is it os.exit(code)? No other function of the library is called exit.
static bool ends_program(const Statement *statement) {
    const Token exit_name = {.start = "exit", .length = 4};
    const Function *function =
        statement->kind == STATEMENT_CALL ? statement->value->function : NULL;
    return function != NULL && function->module->is_library && function->receiver == NULL &&
           same_name(function->name, exit_name);
}

static bool always_leaves(const Statement *statement, bool jumps_count);

// The checker guarantees that one of the cases, or the else, always runs.
static bool match_leaves(const Statement *match, bool jumps_count) {
    for (const Statement *choice = match->body; choice != NULL; choice = choice->next) {
        if (!always_leaves(choice->body, jumps_count)) {
            return false;
        }
    }
    return match->else_token.length == 0 || always_leaves(match->else_body, jumps_count);
}

// True if all the paths of the block go through a return, an error or os.exit, or also a break or a
// continue if jumps_count. A loop never counts: its body may not run.
static bool always_leaves(const Statement *statement, bool jumps_count) {
    for (; statement != NULL; statement = statement->next) {
        if (statement->kind == STATEMENT_RETURN || calls_error(statement) ||
            ends_program(statement) ||
            (jumps_count && (statement->kind == STATEMENT_BREAK ||
                             statement->kind == STATEMENT_CONTINUE))) {
            return true;
        }
        if (statement->kind == STATEMENT_MATCH && match_leaves(statement, jumps_count)) {
            return true;
        }
        // Without else, else_body is empty and so exits nothing.
        if (statement->kind == STATEMENT_IF &&
            always_leaves(statement->body, jumps_count) &&
            always_leaves(statement->else_body, jumps_count)) {
            return true;
        }
    }
    return false;
}

static void check_if(Checker *checker, Statement *statement) {
    check_condition(checker, statement);
    bool *before = save_not_nil(checker);
    learn_from(statement->value, true);
    check_block(checker, statement->body);
    bool *after_body = save_not_nil(checker);

    restore_not_nil(checker, before);
    learn_from(statement->value, false);
    check_block(checker, statement->else_body);

    // A side that ends with return, break or continue does not reach what follows.
    if (always_leaves(statement->body, true)) {
        free(after_body);
    } else if (always_leaves(statement->else_body, true)) {
        restore_not_nil(checker, after_body);
    } else {
        merge_not_nil(checker, after_body);
    }
}

// Finds the case that choice handles, and notes it. NULL after an error.
static const Structure *check_case_name(Checker *checker, const Statement *match,
                                        Statement *choice, const Type *type) {
    choice->value->type = type;
    if (type->kind == TYPE_UNKNOWN) {
        return NULL;
    }
    Structure *found = find_case(type->structure, choice->token);
    if (found == NULL) {
        report_unknown_case(checker, type->structure, choice->token);
        return NULL;
    }
    choice->value->structure = found;
    const Statement *first = match->body;
    while (!same_name(first->token, choice->token)) {
        first = first->next;
    }
    if (first != choice) {
        diagnostic_report_duplicate(error_at(checker, choice->token), DIAG_REPEATED_CASE,
                                    token_text(choice->token), first->token.line);
    }
    unsigned count = 0;
    for (const Parameter *variable = choice->parameters; variable != NULL;
         variable = variable->next) {
        count++;
    }
    return expect_case_values(checker, choice->token, found, count) ? found : NULL;
}

static void check_case(Checker *checker, const Statement *match, Statement *choice,
                       const Type *type) {
    notice_cursor(checker, choice->token);
    const Structure *found = check_case_name(checker, match, choice, type);
    const Field *field = found != NULL ? found->fields : NULL;
    enter_block(checker);
    for (Parameter *parameter = choice->parameters; parameter != NULL;
         parameter = parameter->next) {
        check_variable_name(checker, parameter->name);
        declare_variable(checker, &parameter->variable, parameter->name,
                         field != NULL ? field->type : &type_unknown);
        field = field != NULL ? field->next : NULL;
    }
    check_block(checker, choice->body);
    leave_block(checker);
}

static void check_missing_cases(Checker *checker, const Statement *match,
                                const Structure *enumeration) {
    Text missing = {0};
    for (const Structure *choice = enumeration->cases; choice != NULL; choice = choice->next) {
        const Statement *handled = match->body;
        while (handled != NULL && !same_name(handled->token, choice->name)) {
            handled = handled->next;
        }
        if (handled == NULL) {
            text_add_string(&missing, missing.length > 0 ? ", " : "");
            text_add(&missing, choice->name.start, choice->name.length);
        }
    }
    if (missing.length > 0) {
        diagnostic_report_source(error_at(checker, match->token), DIAG_MISSING_CASE,
                                 (SourceText){missing.bytes, missing.length});
    }
    free(missing.bytes);
}

// What the variables are after one of the paths of a match. after is what the previous paths
// give, or NULL if none reaches the end. Returns the same for all of them.
static bool *join_path(Checker *checker, const Statement *body, bool *after) {
    if (always_leaves(body, true)) {
        return after;
    }
    if (after != NULL) {
        merge_not_nil(checker, after);
    }
    return save_not_nil(checker);
}

// Type of the matched value, or type_unknown after an error.
static const Type *check_matched(Checker *checker, const Statement *match) {
    const Type *type = check_value(checker, match->value);
    if (type->kind != TYPE_ENUM && type->kind != TYPE_UNKNOWN) {
        bool is_optional_enum =
            type->kind == TYPE_OPTIONAL && type->element->kind == TYPE_ENUM;
        diagnostic_report_type(error_at(checker, match->value->token), DIAG_WRONG_MATCH,
                               token_text(match->token),
                               is_optional_enum ? type->element->name : "enum", type->name);
        return &type_unknown;
    }
    return type;
}

static void check_match(Checker *checker, Statement *match) {
    const Type *type = check_matched(checker, match);
    if (type->kind == TYPE_ENUM && match->else_token.length == 0) {
        check_missing_cases(checker, match, type->structure);
    }
    enter_block(checker);
    // Without a name, nobody can modify it: the value stays alive during the whole match.
    declare_variable(checker, &match->collection, (Token){0}, type);
    bool *after = NULL;
    for (Statement *choice = match->body; choice != NULL; choice = choice->next) {
        bool *before = save_not_nil(checker);
        check_case(checker, match, choice, type);
        after = join_path(checker, choice->body, after);
        restore_not_nil(checker, before);
    }
    if (match->else_token.length > 0) {
        check_block(checker, match->else_body);
        after = join_path(checker, match->else_body, after);
    }
    if (after != NULL) {
        restore_not_nil(checker, after);
    }
    leave_block(checker);
}

// Returns true if the body contains a break of this loop. The caller must have
// called forget_assigned: what we know at entry then stays true at exit.
static bool check_loop_body(Checker *checker, Statement *body) {
    bool *before = save_not_nil(checker);
    bool outer_has_break = checker->loop_has_break;
    checker->loop_has_break = false;
    checker->loop_depth++;
    check_block(checker, body);
    checker->loop_depth--;

    bool has_break = checker->loop_has_break;
    checker->loop_has_break = outer_has_break;
    restore_not_nil(checker, before);
    return has_break;
}

static void check_while(Checker *checker, Statement *statement) {
    forget_assigned(checker, statement->body);
    check_condition(checker, statement);
    bool *before = save_not_nil(checker);
    learn_from(statement->value, true);
    bool has_break = check_loop_body(checker, statement->body);
    restore_not_nil(checker, before);
    if (!has_break) {
        learn_from(statement->value, false); // The only way to leave the loop.
    }
}

static void check_bound(Checker *checker, const Statement *loop, Expression *bound) {
    check_value(checker, bound);
    expect_type(checker, bound, &type_int, DIAG_WRONG_BOUND, loop->token);
}

// A variable given by the loop on each turn, which its body cannot modify.
static void declare_loop_variable(Checker *checker, Variable *variable, const Type *type) {
    check_variable_name(checker, variable->name);
    variable->is_counter = true;
    declare_variable(checker, variable, variable->name, type);
}

static void check_for(Checker *checker, Statement *statement) {
    // Before declaring the counter: the bounds do not see it.
    check_bound(checker, statement, statement->value);
    check_bound(checker, statement, statement->limit);
    if (statement->step != NULL) {
        check_bound(checker, statement, statement->step);
    }

    forget_assigned(checker, statement->body);
    enter_block(checker);
    statement->variable.name = statement->token;
    declare_loop_variable(checker, &statement->variable, &type_int);
    check_loop_body(checker, statement->body);
    leave_block(checker);
}

// table is the type of what is walked, first that of the first variable.
static void check_each_body(Checker *checker, Statement *statement, const Type *table,
                            const Type *first) {
    forget_assigned(checker, statement->body);
    enter_block(checker);
    // Without a name, nobody can modify it: the table stays alive the whole loop.
    declare_variable(checker, &statement->collection, (Token){0}, table);
    enter_block(checker);
    declare_loop_variable(checker, &statement->variable, first);
    if (statement->element.name.length > 0) {
        declare_loop_variable(checker, &statement->element,
                              table->kind == TYPE_UNKNOWN ? table : table->element);
    }
    check_loop_body(checker, statement->body);
    leave_block(checker);
    leave_block(checker);
}

// for key, value in pairs(d), or for index, value in ipairs(t).
static void check_for_each(Checker *checker, Statement *statement) {
    const Type *type = check_value(checker, statement->value);
    bool wants_dictionary = statement->token.length == strlen("pairs");
    if (type->kind == TYPE_ANY) {
        statement->value->converted = &type_any_table;
        check_each_body(checker, statement, &type_any_table,
                        wants_dictionary ? &type_any : &type_int);
        return;
    }
    if (type->kind != (wants_dictionary ? TYPE_DICTIONARY : TYPE_ARRAY)) {
        if (type->kind != TYPE_UNKNOWN) {
            diagnostic_report_type(error_at(checker, statement->value->token),
                                   DIAG_WRONG_PAIRS, token_text(statement->token),
                                   wants_dictionary ? "dictionary" : "array", type->name);
        }
        type = &type_unknown;
    }
    const Type *first = type->kind == TYPE_UNKNOWN ? type
                        : wants_dictionary         ? type->key
                                                   : &type_int;
    check_each_body(checker, statement, type, first);
}

static void check_break(Checker *checker, const Statement *statement) {
    checker->loop_has_break = true;
    if (checker->loop_depth == 0) {
        diagnostic_report_source(error_at(checker, statement->token),
                                 DIAG_BREAK_OUTSIDE_LOOP, token_text(statement->token));
    }
}

static void check_continue(Checker *checker, const Statement *statement) {
    if (checker->loop_depth == 0) {
        diagnostic_report_source(error_at(checker, statement->token),
                                 DIAG_CONTINUE_OUTSIDE_LOOP, token_text(statement->token));
    }
}

// Type of the result of an anonymous function, from its first return. NULL if it gives no
// value, or if the value does not say its type: return nil.
static Type *guess_result(Checker *checker, const Statement *statement) {
    if (statement->value == NULL) {
        return NULL;
    }
    const Type *type = check_value(checker, statement->value);
    return type->kind != TYPE_NIL ? (Type *)type : NULL;
}

static void check_return(Checker *checker, Statement *statement) {
    Function *function = checker->function;
    bool is_checked = function->guesses_result;
    if (function->guesses_result) {
        function->guesses_result = false;
        function->return_type = guess_result(checker, statement);
        if (statement->value != NULL && function->return_type == NULL) {
            diagnostic_report_source(error_at(checker, statement->token), DIAG_NIL_RESULT,
                                     token_text(statement->token));
            function->return_type = (Type *)&type_unknown; // One error is enough.
        }
    }
    SourceText function_name = token_text(function->name);

    if (statement->value != NULL && !is_checked) {
        check_value_as(checker, statement->value, function->return_type);
    }
    if (function->return_type != NULL && statement->value == NULL) {
        diagnostic_report_source(error_at(checker, statement->token),
                                 DIAG_MISSING_RETURN_VALUE, function_name);
    } else if (function->return_type == NULL && statement->value != NULL) {
        diagnostic_report_source(error_at(checker, statement->token),
                                 DIAG_UNEXPECTED_RETURN_VALUE, function_name);
    } else if (statement->value != NULL) {
        expect_type(checker, statement->value, function->return_type,
                    DIAG_WRONG_RETURN, function->name);
    }
}

static void check_statement(Checker *checker, Statement *statement) {
    notice_cursor(checker, statement->token);
    switch (statement->kind) {
    case STATEMENT_LOCAL:
        check_local(checker, statement);
        break;
    case STATEMENT_PCALL:
        check_pcall(checker, statement);
        break;
    case STATEMENT_ASSIGN:
        if (statement->place->kind == EXPRESSION_VARIABLE) {
            check_assign_variable(checker, statement);
        } else {
            check_assign_inside(checker, statement);
        }
        break;
    case STATEMENT_CALL:
        if (statement->value->kind == EXPRESSION_METHOD_CALL) {
            check_method_call(checker, statement->value);
        } else {
            check_call(checker, statement->value);
        }
        break;
    case STATEMENT_IF:
        check_if(checker, statement);
        break;
    case STATEMENT_MATCH:
        check_match(checker, statement);
        break;
    case STATEMENT_CASE: // Only inside a match: see check_case.
        break;
    case STATEMENT_WHILE:
        check_while(checker, statement);
        break;
    case STATEMENT_FOR:
        check_for(checker, statement);
        break;
    case STATEMENT_FOR_EACH:
        check_for_each(checker, statement);
        break;
    case STATEMENT_BREAK:
        check_break(checker, statement);
        break;
    case STATEMENT_CONTINUE:
        check_continue(checker, statement);
        break;
    case STATEMENT_RETURN:
        check_return(checker, statement);
        break;
    }
}

static void check_block(Checker *checker, Statement *statement) {
    enter_block(checker);
    for (; statement != NULL; statement = statement->next) {
        check_statement(checker, statement);
    }
    leave_block(checker);
}

// --- Declarations ---

static void check_structure_name(Checker *checker, const Structure *structure) {
    const Structure *first = find_structure(checker->module, structure->name);
    if (find_basic_type(structure->name) != TYPE_UNKNOWN) {
        diagnostic_report_source(error_at(checker, structure->name),
                                 DIAG_REDEFINED_TYPE, token_text(structure->name));
    } else if (first != structure) {
        diagnostic_report_duplicate(error_at(checker, structure->name),
                                    DIAG_DUPLICATE_TYPE, token_text(structure->name),
                                    first->name.line);
    }
}

static void check_weak_field(Checker *checker, const Field *field) {
    const Type *type = field->type;
    if (type->kind == TYPE_OPTIONAL && type->element->kind == TYPE_STRUCT) {
        type->element->structure->has_weak_users = true;
    } else if (type->kind != TYPE_UNKNOWN) {
        diagnostic_report_source(error_at(checker, field->name), DIAG_WRONG_WEAK,
                                 token_text(field->name));
    }
}

static void check_fields(Checker *checker, const Structure *structure) {
    for (Field *field = structure->fields; field != NULL; field = field->next) {
        resolve_type(checker, field->type);
        if (field->is_weak) {
            check_weak_field(checker, field);
        }
        const Field *first = find_field(structure, field->name);
        if (first != field) {
            diagnostic_report_duplicate(error_at(checker, field->name),
                                        DIAG_DUPLICATE_FIELD, token_text(field->name),
                                        first->name.line);
        }
    }
}

static void check_enum(Checker *checker, Structure *enumeration) {
    Type *type = types_new_named(checker->types, enumeration->name);
    type->kind = TYPE_ENUM;
    type->is_resolved = true;
    type->structure = enumeration;
    enumeration->type = type;
    for (const Structure *choice = enumeration->cases; choice != NULL; choice = choice->next) {
        check_fields(checker, choice);
        const Structure *first = find_case(enumeration, choice->name);
        if (first != choice) {
            diagnostic_report_duplicate(error_at(checker, choice->name), DIAG_DUPLICATE_CASE,
                                        token_text(choice->name), first->name.line);
        }
    }
}

static void check_structure(Checker *checker, Structure *structure) {
    check_structure_name(checker, structure);
    if (structure->alias != NULL) {
        resolve_alias(checker, structure);
    } else if (structure->cases != NULL) {
        check_enum(checker, structure);
    } else {
        check_fields(checker, structure);
    }
}

static void check_function_name(Checker *checker, const Function *function) {
    const Function *first = find_function(checker, function->name);

    if (first != function) {
        diagnostic_report_duplicate(error_at(checker, function->name),
                                    DIAG_DUPLICATE_FUNCTION,
                                    token_text(function->name), first->name.line);
    }
}

// The methods that Azur provides since v1.0. A program of v1.0 could already have its own, exported:
// it must still compile, and its other files must still call it.
static bool is_new_method(Token name) {
    return name.length == strlen("slice") && memcmp(name.start, "slice", name.length) == 0;
}

// Another file, visible from here, already gives this method to this type. A program can
// redefine what Azur provides, but only for its own file: so without export.
static void check_method_elsewhere(Checker *checker, const Function *method) {
    const Function *other = find_method_in(checker, method->receiver, method->name, false);
    if (other == NULL && !method->module->is_library) {
        other = find_generic_method(checker, method->receiver, method->name);
    }
    bool is_allowed = !method->is_exported || is_new_method(method->name);
    if (other == NULL || (other->module->is_library && is_allowed)) {
        return;
    }
    diagnostic_report_source(error_at(checker, method->name),
                             other->module->is_library ? DIAG_EXPORTED_REDEFINITION
                                                       : DIAG_PROVIDED_METHOD,
                             token_text(method->name));
}

static void check_method_name(Checker *checker, const Function *method) {
    const Type *receiver = method->receiver;
    const Function *first = find_method(checker, receiver, method->name);
    if (receiver->kind == TYPE_UNKNOWN) {
        return;
    }
    if (receiver->kind == TYPE_OPTIONAL) {
        diagnostic_report_source(error_at(checker, receiver->token),
                                 DIAG_OPTIONAL_RECEIVER, type_text(receiver));
    }
    check_method_elsewhere(checker, method);
    if (first != method) {
        diagnostic_report_duplicate(error_at(checker, method->name),
                                    DIAG_DUPLICATE_FUNCTION, token_text(method->name),
                                    first->name.line);
    }
    if (receiver->kind == TYPE_STRUCT &&
        find_field(receiver->structure, method->name) != NULL) {
        diagnostic_report_source(error_at(checker, method->name), DIAG_METHOD_IS_FIELD,
                                 token_text(method->name));
    }
}

static void check_self(Checker *checker, const Function *method) {
    const Token self = {.start = "self", .length = 4};
    const Parameter *first = method->parameters;
    if (first == NULL || !same_name(first->name, self) ||
        !same_type(first->type, method->receiver)) {
        diagnostic_report_source(error_at(checker, method->name), DIAG_WRONG_SELF,
                                 token_text(method->name));
    }
}

static bool is_library_character(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           c == '_' || c == '-' || c == '.' || c == '+';
}

static bool is_extern_type(const Type *type) {
    return is_c_type(type) || type->kind == TYPE_INT || type->kind == TYPE_FLOAT ||
           type->kind == TYPE_BOOL || type->kind == TYPE_C_POINTER ||
           is_optional_pointer(type) || type->kind == TYPE_UNKNOWN;
}

// A function cannot return a c_string: nobody would know when to free it.
static bool is_callback_type(const Type *type) {
    bool possible = type->kind == TYPE_FUNCTION &&
                    (type->element == NULL || (is_extern_type(type->element) &&
                                               type->element->kind != TYPE_C_STRING));
    for (size_t i = 0; possible && i < type->parameter_count; i++) {
        possible = is_extern_type(type->parameters[i]);
    }
    return possible;
}

static void check_extern_type(Checker *checker, const Type *type, bool is_parameter) {
    if (!is_extern_type(type) && !(is_parameter && is_callback_type(type))) {
        diagnostic_report_source(error_at(checker, type->token), DIAG_NOT_A_C_TYPE,
                                 type_text(type));
    }
}

// An extern function keeps its name in the executable: it must be neither that of the
// real main, nor that of a function of the runtime or the program.
static void check_extern_name(Checker *checker, Token name) {
    const char *prefix = "azur_";
    const Token main_name = {.start = "main", .length = 4};
    bool has_prefix = name.length >= strlen(prefix) &&
                      memcmp(name.start, prefix, strlen(prefix)) == 0;
    if (has_prefix || same_name(name, main_name)) {
        diagnostic_report_source(error_at(checker, name), DIAG_RESERVED_EXTERN,
                                 token_text(name));
    }
}

static void check_extern_parameters(Checker *checker, const Function *function) {
    for (const Parameter *parameter = function->parameters; parameter != NULL;
         parameter = parameter->next) {
        check_extern_type(checker, parameter->type, true);
        const Parameter *first = function->parameters;
        while (!same_name(first->name, parameter->name)) {
            first = first->next;
        }
        const Token ignored = {.start = "_", .length = 1};
        if (first != parameter && !same_name(first->name, ignored)) {
            diagnostic_report_duplicate(error_at(checker, parameter->name),
                                        DIAG_DUPLICATE_VARIABLE,
                                        token_text(parameter->name), first->name.line);
        }
    }
}

static bool same_optional_type(const Type *left, const Type *right) {
    return left != NULL && right != NULL ? same_type(left, right) : left == right;
}

static bool same_signature(const Function *left, const Function *right) {
    const Parameter *a = left->parameters;
    const Parameter *b = right->parameters;
    while (a != NULL && b != NULL && same_type(a->type, b->type)) {
        a = a->next;
        b = b->next;
    }
    return a == NULL && b == NULL &&
           same_optional_type(left->return_type, right->return_type);
}

// Two files can declare the same C function: there is only one in
// the executable, so it must have the same types everywhere.
static void check_extern_elsewhere(Checker *checker, const Function *function) {
    for (const Module *module = checker->modules; module != checker->module;
         module = module->next) {
        const Function *other = find_module_function(module, function->name);
        if (other != NULL && ast_is_extern(other) && !same_signature(function, other)) {
            diagnostic_report_source(error_at(checker, function->name),
                                     DIAG_DIFFERENT_EXTERN, token_text(function->name));
            return;
        }
    }
}

static void check_extern(Checker *checker, const Function *function) {
    check_extern_name(checker, function->name);
    check_extern_elsewhere(checker, function);
    // Without the quotes. The name will be given to the linker.
    const char *library = function->library.start + 1;
    size_t length = function->library.length - 2;
    bool valid = length > 0;
    for (size_t i = 0; i < length; i++) {
        valid = valid && is_library_character(library[i]);
    }
    if (!valid) {
        diagnostic_report_source(error_at(checker, function->library), DIAG_WRONG_LIBRARY,
                                 token_text(function->library));
    }

    check_extern_parameters(checker, function);
    if (function->return_type != NULL) {
        check_extern_type(checker, function->return_type, false);
    }
}

// First pass: everything the calls need to know.
static void check_signature(Checker *checker, Function *function) {
    if (function->receiver != NULL) {
        resolve_type(checker, function->receiver);
        check_method_name(checker, function);
    } else {
        check_function_name(checker, function);
    }
    checker->in_extern = ast_is_extern(function);

    for (Parameter *parameter = function->parameters; parameter != NULL;
         parameter = parameter->next) {
        parameter->variable.type = resolve_type(checker, parameter->type);
        if (ast_is_extern(function) && parameter->type->kind == TYPE_FUNCTION) {
            // An error in the given function must go through C, then leave the caller.
            checker->program->has_callbacks = true;
            checker->program->has_pcall = true;
        }
    }
    if (function->return_type != NULL) {
        resolve_type(checker, function->return_type);
    }
    function->type = function_type(checker, function);
    checker->in_extern = false;
    if (function->receiver != NULL) {
        check_self(checker, function);
    }
    // The library calls the runtime: it is allowed every type.
    if (ast_is_extern(function) && !checker->module->is_library) {
        check_extern(checker, function);
    }
}

static bool exports_something(const Module *module) {
    for (const Function *function = module->functions; function != NULL;
         function = function->next) {
        if (function->is_exported) {
            return true;
        }
    }
    for (const Structure *structure = module->structures; structure != NULL;
         structure = structure->next) {
        if (structure->is_exported) {
            return true;
        }
    }
    return false;
}

static void check_main(Checker *checker, bool must_run) {
    const Token main_name = {.start = "main", .length = 4, .line = 1, .column = 1};
    const Function *function = find_function(checker, main_name);

    if (function == NULL) {
        if (must_run || !exports_something(checker->module)) {
            diagnostic_report_source(error_at(checker, main_name), DIAG_MISSING_MAIN,
                                     token_text(main_name));
        }
    } else if (function->parameters != NULL || function->return_type != NULL) {
        diagnostic_report_source(error_at(checker, function->name),
                                 DIAG_WRONG_MAIN, token_text(function->name));
    }
}

// Makes result visible, the returned value. A parameter of the same name would be hidden.
static void declare_result(Checker *checker, Function *function, Token position) {
    Token name = position;
    name.start = "result";
    name.length = strlen(name.start);
    const Variable *existing = find_variable(checker, name);
    if (existing != NULL && !existing->is_global) {
        diagnostic_report_duplicate(error_at(checker, existing->name),
                                    DIAG_DUPLICATE_VARIABLE, token_text(name),
                                    position.line);
    }
    function->result.is_counter = true; // It can never be modified.
    declare_variable(checker, &function->result, name, function->return_type);
}

static void check_contract(Checker *checker, const Contract *contract) {
    check_value(checker, contract->condition);
    expect_type(checker, contract->condition, &type_bool, DIAG_WRONG_CONDITION,
                contract->keyword);
}

// With only the visible parameters, before the body. A contract tells us nothing about
// nil afterwards: --release removes it.
static void check_contracts(Checker *checker, Function *function) {
    for (const Contract *contract = function->contracts; contract != NULL;
         contract = contract->next) {
        if (contract->keyword.kind == TOKEN_REQUIRES) {
            check_contract(checker, contract);
        }
    }

    enter_block(checker);
    for (const Contract *contract = function->contracts; contract != NULL;
         contract = contract->next) {
        if (contract->keyword.kind == TOKEN_ENSURES) {
            if (function->result.type == NULL && function->return_type != NULL) {
                declare_result(checker, function, contract->keyword);
            }
            check_contract(checker, contract);
        }
    }
    leave_block(checker);
}

// Second pass.
static void check_body(Checker *checker, Function *function) {
    function->is_checked = true;
    // The parameters are in the same block as the body: a local cannot
    // therefore reuse their name.
    enter_block(checker);
    for (Parameter *parameter = function->parameters; parameter != NULL;
         parameter = parameter->next) {
        check_variable_name(checker, parameter->name);
        declare_variable(checker, &parameter->variable, parameter->name,
                         parameter->variable.type);
    }
    check_contracts(checker, function);
    for (Statement *statement = function->body; statement != NULL;
         statement = statement->next) {
        check_statement(checker, statement);
    }
    leave_block(checker);

    bool must_return =
        function->return_type != NULL && function->return_type->kind != TYPE_UNKNOWN;
    if (must_return && !always_leaves(function->body, false)) {
        diagnostic_report_source(error_at(checker, function->name),
                                 DIAG_MISSING_RETURN, token_text(function->name));
    }
}

static void check_imports(Checker *checker) {
    for (const Import *import = checker->module->imports; import != NULL;
         import = import->next) {
        if (find_import(checker, import->name) != import->module) {
            diagnostic_report_source(error_at(checker, import->name), DIAG_DUPLICATE_IMPORT,
                                     token_text(import->name));
        }
        if (find_basic_type(import->name) != TYPE_UNKNOWN) {
            diagnostic_report_source(error_at(checker, import->name), DIAG_REDEFINED_TYPE,
                                     token_text(import->name));
        } else if (find_builtin(import->name) != BUILTIN_NONE) {
            diagnostic_report_source(error_at(checker, import->name),
                                     DIAG_REDEFINED_BUILTIN, token_text(import->name));
        }
        for (const Function *method = import->module->functions; method != NULL;
             method = method->next) {
            if (method->receiver != NULL && method->is_exported &&
                find_method_in(checker, method->receiver, method->name, false) != method) {
                diagnostic_report_source(error_at(checker, import->name),
                                         DIAG_METHOD_CONFLICT, token_text(method->name));
            }
        }
    }
}

// Signatures first: a function can be called before its definition.
static void check_declarations(Checker *checker, const Module *module) {
    check_imports(checker);
    for (Structure *structure = module->structures; structure != NULL;
         structure = structure->next) {
        check_structure(checker, structure);
    }
    for (Function *function = module->functions; function != NULL;
         function = function->next) {
        if (!function->is_generic) {
            check_signature(checker, function);
        }
    }
}

static void check_bodies(Checker *checker, const Module *module) {
    checker->variables = NULL; // Those of the previous module are not visible here.
    checker->function = NULL;
    checker->in_global = true;
    for (Statement *global = module->globals; global != NULL; global = global->next) {
        if (global->kind == STATEMENT_PCALL) {
            diagnostic_report_source(error_at(checker, global->token), DIAG_PCALL_OUTSIDE,
                                     token_text(global->token));
            // Known but faulty: their uses will not give other errors.
            declare_pcall_variable(checker, &global->variable, &type_unknown);
            declare_pcall_variable(checker, &global->pcall_result, &type_unknown);
            declare_pcall_variable(checker, &global->pcall_message, &type_unknown);
        } else {
            check_local(checker, global);
        }
    }
    checker->in_global = false;
    for (Function *function = module->functions; function != NULL;
         function = function->next) {
        checker->function = function;
        // An instance of a generic method was checked when it was created.
        if (!ast_is_extern(function) && !function->is_generic && !function->is_checked) {
            check_body(checker, function);
        }
    }
}

// --- For azur lsp ---

const char *checker_builtin_name(size_t index) {
    return index < builtin_count ? builtin_names[index].name.start : NULL;
}

const char *checker_type_name(size_t index) {
    return index < basic_type_count ? basic_types[index].name.start : NULL;
}

const Function *checker_next_visible(const Program *program, const Module *module,
                                     const Function *previous, bool is_generic) {
    const Checker checker = {.modules = program->modules, .module = module};
    return next_visible(&checker, previous, is_generic);
}

bool checker_accepts_receiver(const Function *method, const Type *type) {
    return method->is_generic ? method->receiver->kind == type->kind
                              : same_type(method->receiver, type);
}

bool checker_check(Diagnostics *diagnostics, Program *program, bool must_run) {
    Checker checker = {.diagnostics = diagnostics, .program = program,
                       .modules = program->modules,
                       .types = &program->types};

    for (const Module *module = program->modules; module != NULL; module = module->next) {
        checker.module = module;
        diagnostics->file = module->file;
        check_declarations(&checker, module);
    }
    check_main(&checker, must_run); // The main file is the last one.
    for (const Module *module = program->modules; module != NULL; module = module->next) {
        checker.module = module;
        diagnostics->file = module->file;
        check_bodies(&checker, module);
    }
    return diagnostics->count == 0;
}
