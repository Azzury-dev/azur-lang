// Rôle : troisième étape, vérifier les noms et les types.
// Reçoit : l'arbre construit par le parser.
// Produit : le même arbre avec ses types remplis, ou des erreurs dans
//           diagnostics.
//
// Il y a deux passages : d'abord les signatures de toutes les fonctions, puis
// leurs corps. Une fonction peut ainsi être appelée avant sa définition.
//
// Le vérificateur continue après une erreur. Ce qui est fautif reçoit
// TYPE_UNKNOWN, un type que toutes les règles acceptent en silence : une faute
// n'en provoque donc pas d'autres plus loin.

#include "checker.h"

#include "memory.h"

#include <stdlib.h>
#include <string.h>

typedef struct {
    Diagnostics *diagnostics;
    Module *modules;       // Tous les fichiers. Un module suit ceux qu'il importe.
    const Module *module;  // Fichier en cours de vérification.
    TypeList *types;       // Reçoit les types déduits.
    Function *function;   // Fonction dont on vérifie le corps.
    Variable *variables;  // Variables visibles, la plus récente en premier.
    int block_depth;
    int loop_depth;       // Nombre de boucles autour de l'instruction.
    bool in_global;       // Pendant le calcul d'un local en haut du fichier.
    bool in_extern;       // Pendant la vérification d'une signature extern.
    bool loop_has_break;  // Un break a été vu dans la boucle en cours.
    bool has_pcall;       // Un pcall a été vu dans le programme.
} Checker;

static SourcePosition error_at(const Checker *checker, Token token) {
    return (SourcePosition){checker->diagnostics, token.line, token.column};
}

static bool same_name(Token a, Token b) {
    // memcmp refuse NULL, que contient un nom absent (longueur 0).
    return a.length == b.length &&
           (a.length == 0 || memcmp(a.start, b.start, a.length) == 0);
}

// --- Suggestions ---

// Au-delà, on ne propose rien : cela permet un tableau de taille fixe.
#define MAX_SUGGESTION_LENGTH 64

static int min(int a, int b) {
    return a < b ? a : b;
}

// Nombre minimal de lettres à ajouter, retirer ou remplacer pour passer de a
// à b (distance de Levenshtein). Les deux noms ont au plus
// MAX_SUGGESTION_LENGTH lettres.
static int name_distance(Token a, Token b) {
    // row[j] : distance entre les lettres de a déjà lues et les j premières de b.
    int row[MAX_SUGGESTION_LENGTH + 1];
    for (size_t j = 0; j <= b.length; j++) {
        row[j] = (int)j;
    }

    for (size_t i = 1; i <= a.length; i++) {
        int diagonal = row[0]; // row[j - 1] de la ligne précédente.
        row[0] = (int)i;
        for (size_t j = 1; j <= b.length; j++) {
            int above = row[j];
            int replace = diagonal + (a.start[i - 1] == b.start[j - 1] ? 0 : 1);
            row[j] = min(replace, min(above, row[j - 1]) + 1);
            diagonal = above;
        }
    }
    return row[b.length];
}

// Nom le plus proche trouvé jusqu'ici.
typedef struct {
    Token wanted;
    Token best; // Longueur 0 : rien d'assez proche.
    int best_distance;
} Suggestion;

static Suggestion start_suggestion(Token wanted) {
    // Environ une faute pour trois lettres : au-delà, le nom proposé n'aurait
    // plus grand-chose à voir.
    int maximum = ((int)wanted.length + 1) / 3;
    return (Suggestion){.wanted = wanted, .best_distance = maximum + 1};
}

static void consider_name(Suggestion *suggestion, Token candidate) {
    if (candidate.length == 0 || // Une variable cachée.
        suggestion->wanted.length > MAX_SUGGESTION_LENGTH ||
        candidate.length > MAX_SUGGESTION_LENGTH) {
        return;
    }
    int distance = name_distance(suggestion->wanted, candidate);
    if (distance < suggestion->best_distance) {
        suggestion->best = candidate;
        suggestion->best_distance = distance;
    }
}

// --- Recherche ---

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

// Vrai si le fichier en cours peut utiliser cette fonction sans écrire le nom d'un module.
// Les fonctions extern du prélude ne servent qu'à lui.
static bool is_visible(const Checker *checker, const Function *function) {
    if (function->module == checker->module) {
        return true;
    }
    if (function->module->is_prelude) {
        return !ast_is_extern(function);
    }
    if (function->receiver == NULL || !function->is_exported) {
        return false;
    }
    // bob:soigner() n'a pas de place pour le nom du module. Une méthode écrite dans le même
    // fichier que son type le suit donc partout, même là où ce fichier n'est pas importé.
    const Structure *structure = function->receiver->structure;
    return is_imported(checker, function->module) ||
           (structure != NULL &&
            find_structure(function->module, structure->name) == structure);
}

// Pour parcourir toutes les fonctions visibles depuis le fichier en cours. previous est
// la dernière trouvée, ou NULL pour commencer. Renvoie NULL à la fin.
static Function *next_function(const Checker *checker, const Function *previous) {
    const Module *module = previous != NULL ? previous->module : checker->modules;
    Function *function = previous != NULL ? previous->next : module->functions;
    while (true) {
        for (; function != NULL; function = function->next) {
            if (is_visible(checker, function)) {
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

static Function *find_function(const Checker *checker, Token name) {
    for (Function *function = next_function(checker, NULL); function != NULL;
         function = next_function(checker, function)) {
        if (function->receiver == NULL && same_name(function->name, name)) {
            return function;
        }
    }
    return NULL;
}

static Function *find_method(const Checker *checker, const Type *receiver, Token name) {
    for (Function *function = next_function(checker, NULL); function != NULL;
         function = next_function(checker, function)) {
        if (function->receiver != NULL && same_type(function->receiver, receiver) &&
            same_name(function->name, name)) {
            return function;
        }
    }
    return NULL;
}

// Module importé sous ce nom, ou NULL.
static const Module *find_import(const Checker *checker, Token name) {
    for (const Import *import = checker->module->imports; import != NULL;
         import = import->next) {
        if (same_name(import->name, name)) {
            return import->module;
        }
    }
    return NULL;
}

// Fonction d'un module importé, même privée.
static Function *find_module_function(const Module *module, Token name) {
    for (Function *function = module->functions; function != NULL;
         function = function->next) {
        if (function->receiver == NULL && same_name(function->name, name)) {
            return function;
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

static Variable *find_variable(const Checker *checker, Token name) {
    for (Variable *variable = checker->variables; variable != NULL;
         variable = variable->previous) {
        if (same_name(variable->name, name)) {
            return variable;
        }
    }
    return NULL;
}

// --- Variables ---

static void report_unknown_variable(Checker *checker, Token name) {
    // Un local de fichier déclaré plus bas existe, mais il est calculé plus tard.
    for (const Statement *global = checker->module->globals; global != NULL;
         global = global->next) {
        if (checker->in_global && same_name(global->token, name)) {
            diagnostic_report_source(error_at(checker, name), DIAG_GLOBAL_TOO_EARLY,
                                     token_text(name));
            return;
        }
    }
    Suggestion suggestion = start_suggestion(name);
    for (const Variable *variable = checker->variables; variable != NULL;
         variable = variable->previous) {
        consider_name(&suggestion, variable->name);
    }
    diagnostic_report_unknown(error_at(checker, name), DIAG_UNKNOWN_VARIABLE,
                              token_text(name), token_text(suggestion.best));
}

// Rend la variable visible jusqu'à la fin du bloc. Elle est rangée dans son
// nœud de l'arbre : rien à allouer ni à libérer ici.
static void declare_variable(Checker *checker, Variable *variable, Token name,
                             const Type *type) {
    const Variable *existing = find_variable(checker, name);
    if (existing != NULL && existing->block_depth == checker->block_depth) {
        diagnostic_report_duplicate(error_at(checker, name), DIAG_DUPLICATE_VARIABLE,
                                    token_text(name), existing->name.line);
        // On ne sait plus laquelle des deux est voulue ensuite.
        type = &type_unknown;
    }

    variable->name = name;
    variable->type = type;
    variable->block_depth = checker->block_depth;
    variable->is_assigned = false;
    variable->is_not_nil = false;
    variable->is_global = checker->in_global;
    variable->not_nil_if_true = NULL;
    variable->not_nil_if_false = NULL;
    variable->previous = checker->variables;
    checker->variables = variable;
}

// À appeler pour chaque local et chaque paramètre : un nom désigne soit une
// variable, soit une fonction, jamais les deux.
static void check_variable_name(Checker *checker, Token name) {
    if (find_function(checker, name) != NULL || find_builtin(name) != BUILTIN_NONE) {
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
};
static const size_t basic_type_count = sizeof(basic_types) / sizeof(basic_types[0]);

// TYPE_UNKNOWN si ce nom n'est pas celui d'un type fourni par Azur.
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

// Type vu par l'appelant d'une fonction : les types du C sont convertis.
static const Type *argument_type(const Type *type) {
    switch (type->kind) {
    case TYPE_C_INT:
        return &type_int;
    case TYPE_C_STRING:
        return &type_string;
    default:
        return type;
    }
}

static const Type *result_type(const Function *function) {
    if (function->return_type == NULL) {
        return &type_nothing;
    }
    // Une fonction C peut toujours renvoyer NULL à la place d'un texte.
    return function->return_type->kind == TYPE_C_STRING
               ? &type_optional_string
               : argument_type(function->return_type);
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

// Pour T?, {T} et {[K]: T}. T ne peut jamais être lui-même un U?.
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

// Pour joueur.Joueur. Renvoie NULL après avoir signalé une erreur.
static Structure *find_imported_structure(Checker *checker, const Type *type) {
    // Le parser ne crée ce genre de type que pour un module importé.
    Structure *structure = find_structure(find_import(checker, type->module), type->token);
    if (structure == NULL || !structure->is_exported) {
        diagnostic_report_source(error_at(checker, type->token),
                                 structure == NULL ? DIAG_UNKNOWN_IN_MODULE : DIAG_PRIVATE,
                                 token_text(type->token));
        return NULL;
    }
    return structure;
}

// Remplace un type écrit dans le source par ce qu'il désigne. Renvoie ce type.
static const Type *resolve_type(Checker *checker, Type *type) {
    if (type->key != NULL) {
        resolve_key(checker, type);
    }
    if (type->element != NULL) {
        resolve_derived(checker, type);
        return type;
    }
    if (type->module.length > 0) {
        type->structure = find_imported_structure(checker, type);
        type->kind = type->structure != NULL ? TYPE_STRUCT : TYPE_UNKNOWN;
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
    type->structure = find_structure(checker->module, type->token);
    if (type->structure != NULL) {
        type->kind = TYPE_STRUCT;
    } else {
        report_unknown_type(checker, type->token);
    }
    return type;
}

// Un any peut-il contenir une valeur de ce type ?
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
        return type->key->kind == TYPE_ANY; // Seulement type_any_table.
    default:
        return false;
    }
}

// Vérifie le type d'une expression déjà analysée. kind et subject disent à quoi
// elle sert : opérande de '+', argument de 'f'... Renvoie false si le type est
// faux, ou inconnu à cause d'une erreur déjà signalée. Un T ou nil est accepté à la
// place d'un T?, et un any à la place d'un type simple ou l'inverse : on note alors la
// conversion à faire.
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
    // Vers any, ou depuis any avec un contrôle à l'exécution.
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

// --- Appels ---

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

// Renvoie false si l'appel n'a pas entre minimum et maximum arguments. Inutile alors de
// comparer les types : on ne sait pas quel argument manque.
static bool expect_argument_count(Checker *checker, const Expression *call,
                                  int minimum, int maximum) {
    int count = 0;
    for (const Expression *argument = call->arguments; argument != NULL;
         argument = argument->next) {
        count++;
    }
    if (maximum == 0 && call->kind == EXPRESSION_METHOD_CALL) {
        return false; // Il manque self : déjà signalé dans la méthode.
    }
    if (call->kind == EXPRESSION_METHOD_CALL) {
        // Ce qui est avant les deux-points n'est pas un argument pour l'auteur.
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

static void check_arguments(Checker *checker, Expression *call,
                            const Function *function) {
    int maximum = 0;
    int minimum = 0; // Sans les derniers paramètres de type T?, qui peuvent manquer.
    for (const Parameter *parameter = function->parameters; parameter != NULL;
         parameter = parameter->next) {
        maximum++;
        // Un type inconnu est peut-être un T? mal écrit, déjà signalé.
        if (parameter->type->kind != TYPE_OPTIONAL &&
            parameter->type->kind != TYPE_UNKNOWN) {
            minimum = maximum;
        }
    }
    if (!expect_argument_count(checker, call, minimum, maximum)) {
        return;
    }

    Expression **argument = &call->arguments;
    for (const Parameter *parameter = function->parameters; parameter != NULL;
         parameter = parameter->next) {
        if (*argument == NULL) {
            // On complète l'arbre : le générateur n'a ainsi aucun cas particulier.
            *argument = ast_new_expression(EXPRESSION_NIL, call->token);
            (*argument)->type = &type_nil;
        }
        expect_type(checker, *argument, argument_type(parameter->type),
                    DIAG_WRONG_ARGUMENT, call->token);
        argument = &(*argument)->next;
    }
}

static bool is_printable(const Type *type) {
    return type->kind == TYPE_INT || type->kind == TYPE_FLOAT ||
           type->kind == TYPE_BOOL || type->kind == TYPE_STRING ||
           type->kind == TYPE_ANY || type->kind == TYPE_UNKNOWN;
}

// print, int, float, string, error et type ont toutes un seul argument. Les autres fonctions fournies
// sont dans prelude.azr.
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
                                   "int, float ou bool", argument->type->name);
        }
        return &type_string;
    case BUILTIN_PRINT:
        if (valid && !is_printable(argument->type)) {
            diagnostic_report_type(error_at(checker, argument->token),
                                   DIAG_WRONG_ARGUMENT, token_text(call->token),
                                   "int, float, bool ou string", argument->type->name);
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

// parameter est celui du premier argument, ou NULL si la fonction est inconnue. Une
// erreur est alors signalée ailleurs : type_unknown évite d'en ajouter une par table.
static void check_argument_values(Checker *checker, Expression *argument,
                                  const Parameter *parameter) {
    for (; argument != NULL; argument = argument->next) {
        check_value_as(checker, argument,
                       parameter != NULL ? argument_type(parameter->type)
                                         : &type_unknown);
        parameter = parameter != NULL ? parameter->next : NULL;
    }
}

// Fin commune aux appels de fonctions et de méthodes, une fois function trouvée.
static const Type *check_function_call(Checker *checker, Expression *call,
                                       Function *function) {
    check_arguments(checker, call, function);
    // Une fonction du même fichier pourrait lire un local qui n'a pas encore de valeur.
    if (checker->in_global && function->module == checker->module &&
        !ast_is_extern(function)) {
        diagnostic_report_source(error_at(checker, call->token), DIAG_CALL_IN_GLOBAL,
                                 token_text(call->token));
    }
    function->is_called = true;
    call->function = function;
    call->type = result_type(function);
    return call->type;
}

// Fonction appelée par joueur.creer(). Renvoie NULL après avoir signalé une erreur.
static Function *find_imported_function(Checker *checker, const Expression *call) {
    // Le parser ne crée ce genre d'appel que pour un module importé.
    const Module *module = find_import(checker, call->module);
    Function *function = find_module_function(module, call->token);
    if (function == NULL || !function->is_exported) {
        diagnostic_report_source(error_at(checker, call->token),
                                 function == NULL ? DIAG_UNKNOWN_IN_MODULE : DIAG_PRIVATE,
                                 token_text(call->token));
        return NULL;
    }
    return function;
}

// Peut renvoyer TYPE_NOTHING : c'est permis quand l'appel sert d'instruction.
static const Type *check_call(Checker *checker, Expression *call) {
    bool is_imported_call = call->module.length > 0;
    call->builtin = is_imported_call ? BUILTIN_NONE : find_builtin(call->token);
    if (call->builtin != BUILTIN_NONE) {
        for (Expression *argument = call->arguments; argument != NULL;
             argument = argument->next) {
            check_value(checker, argument);
        }
        call->type = check_builtin_call(checker, call);
        return call->type;
    }
    Function *function = is_imported_call ? find_imported_function(checker, call)
                                          : find_function(checker, call->token);
    check_argument_values(checker, call->arguments,
                          function != NULL ? function->parameters : NULL);
    if (function == NULL) {
        if (!is_imported_call) {
            report_unknown_function(checker, call->token);
        }
        call->type = &type_unknown;
        return call->type;
    }
    return check_function_call(checker, call, function);
}

// Un autre fichier a-t-il cette méthode sans l'exporter ?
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
        find_method(checker, receiver->element, name) != NULL) {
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
    diagnostic_report_unknown(error_at(checker, name), DIAG_UNKNOWN_METHOD,
                              token_text(name), token_text(suggestion.best));
}

// Comme check_call, mais la fonction dépend aussi du type avant les deux-points.
static const Type *check_method_call(Checker *checker, Expression *call) {
    const Type *receiver = check_value(checker, call->arguments);
    Function *method = find_method(checker, receiver, call->token);
    // Le premier paramètre, self, correspond à ce qui est avant les deux-points. Il
    // peut manquer si la méthode est fautive.
    const Parameter *parameter = method != NULL ? method->parameters : NULL;
    check_argument_values(checker, call->arguments->next,
                          parameter != NULL ? parameter->next : NULL);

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

// Vérifie une valeur « champ = valeur » et retrouve son champ.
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
    // Sans noms, tous les champs manqueraient : l'erreur est déjà claire.
    if (all_named) {
        check_missing_fields(checker, table, structure);
    }
}

// array est le type du tableau. entry et les valeurs suivantes ne sont pas vérifiées.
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

// Comme en Lua, nom = valeur a pour clé le texte "nom".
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

// Déduit le type d'un tableau d'après sa première valeur.
static const Type *infer_array(Checker *checker, const Expression *table) {
    Expression *first = table->arguments;
    const Type *element = check_value(checker, first);
    if (element->kind == TYPE_NIL || element->kind == TYPE_OPTIONAL) {
        diagnostic_report_source(error_at(checker, first->token),
                                 DIAG_ARRAY_OF_OPTIONAL, token_text(first->token));
        element = &type_unknown;
    }
    // element est déjà résolu : personne ne le modifiera malgré la conversion.
    Type *array = types_new_array(checker->types, (Type *)element, table->token);
    check_elements(checker, array, first->next);
    return element->kind == TYPE_UNKNOWN ? &type_unknown : array;
}

// Clé d'une table any : un string, un int, ou un any contrôlé à l'exécution.
static void check_any_key(Checker *checker, Expression *key, bool accepts_any) {
    TypeKind kind = check_value(checker, key)->kind;
    if (kind != TYPE_STRING && kind != TYPE_INT && kind != TYPE_UNKNOWN &&
        (kind != TYPE_ANY || !accepts_any)) {
        diagnostic_report_type(error_at(checker, key->token), DIAG_WRONG_KEY,
                               type_text(&type_any), "string ou int", key->type->name);
    }
}

// Table écrite là où un any est attendu. Une valeur sans clé reçoit 1, puis 2...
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

// Une table seule ne dit pas toujours son type : c'est expected, le type de l'endroit
// où elle va, qui le donne. NULL s'il est inconnu.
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

// x.nom ou x[clé], où x est un any : il doit contenir une table à l'exécution.
static const Type *use_any_as_table(const Expression *access) {
    access->left->converted = &type_any_table;
    return &type_any;
}

static const Type *check_field(Checker *checker, Expression *access) {
    const Type *owner = check_value(checker, access->left);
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
        // Pour un Joueur?, citer Joueur fait comprendre qu'il faut tester nil.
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

static const Type *check_index(Checker *checker, const Expression *access) {
    const Type *owner = check_value(checker, access->left);
    if (owner->kind == TYPE_ANY) {
        check_any_key(checker, access->right, true);
        return use_any_as_table(access);
    }
    if (owner->kind == TYPE_DICTIONARY) {
        check_key(checker, owner, access->right);
        if (owner->element->kind == TYPE_ANY) {
            return owner->element; // Peut déjà valoir nil.
        }
        // Une clé peut être absente. element est déjà résolu : personne ne le modifiera.
        return types_new_optional(checker->types, owner->element, access->token);
    }
    check_value(checker, access->right);
    if (owner->kind == TYPE_ARRAY) {
        expect_type(checker, access->right, &type_int, DIAG_WRONG_INDEX, access->token);
        return owner->element;
    }
    if (owner->kind != TYPE_UNKNOWN) {
        // Même idée que dans check_field.
        bool is_optional_table =
            owner->kind == TYPE_OPTIONAL && (owner->element->kind == TYPE_ARRAY ||
                                             owner->element->kind == TYPE_DICTIONARY);
        diagnostic_report_type(error_at(checker, access->token), DIAG_WRONG_INDEXED,
                               token_text(access->token),
                               is_optional_table ? owner->element->name
                                                 : "tableau ou dictionnaire",
                               owner->name);
    }
    return &type_unknown;
}

// --- Tests de nil ---
// Après « if x ~= nil then », x n'est plus un T? mais un T : c'est is_not_nil. Seules
// les variables d'une fonction sont suivies. Un champ, ou un local de fichier, pourrait
// être modifié ailleurs entre le test et l'utilisation.

// Copie de is_not_nil pour toutes les variables visibles. À rendre à
// restore_not_nil ou merge_not_nil.
static bool *save_not_nil(const Checker *checker) {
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

static void restore_not_nil(Checker *checker, bool *saved) {
    size_t index = 0;
    for (Variable *variable = checker->variables; variable != NULL;
         variable = variable->previous) {
        variable->is_not_nil = saved[index++];
    }
    free(saved);
}

// Deux chemins se rejoignent : on ne garde que ce qui est sûr sur les deux.
static void merge_not_nil(Checker *checker, bool *other) {
    size_t index = 0;
    for (Variable *variable = checker->variables; variable != NULL;
         variable = variable->previous) {
        variable->is_not_nil = variable->is_not_nil && other[index];
        index++;
    }
    free(other);
}

// variable va changer : ce que nous apprend le ok d'un pcall ne vaut plus pour elle.
static void forget_pcall(Checker *checker, const Variable *changed) {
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

// Retient ce que nous apprend une condition déjà vérifiée, si elle vaut outcome.
static void learn_from(const Expression *condition, bool outcome) {
    TokenKind operator = condition->token.kind;
    if (condition->kind == EXPRESSION_UNARY && operator == TOKEN_NOT) {
        learn_from(condition->right, !outcome);
        return;
    }
    if (condition->kind == EXPRESSION_VARIABLE && condition->variable != NULL) {
        // Le ok d'un pcall. Pour les autres variables, les deux valent NULL.
        Variable *learned = outcome ? condition->variable->not_nil_if_true
                                    : condition->variable->not_nil_if_false;
        if (learned != NULL) {
            learned->is_not_nil = true;
        }
        return;
    }
    if (condition->kind != EXPRESSION_BINARY) {
        return;
    }
    // Un and vrai a ses deux côtés vrais, un or faux a ses deux côtés faux.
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
            compared->type->kind == TYPE_OPTIONAL && !compared->variable->is_global) {
            compared->variable->is_not_nil = true;
        }
    }
}

// value vient d'être rangée dans variable.
static void learn_value(Variable *variable, const Expression *value) {
    variable->is_not_nil = variable->type->kind == TYPE_OPTIONAL && !variable->is_global &&
                           value->type->kind != TYPE_NIL &&
                           value->type->kind != TYPE_OPTIONAL &&
                           value->type->kind != TYPE_ANY; // Un any peut valoir nil.
}

// Avant une boucle : son corps pourra remettre nil dans les variables qu'il modifie,
// et revenir ensuite au début. On compare des noms, car le corps n'est pas encore
// vérifié : au pire, on oublie une variable de trop.
static void forget_assigned(Checker *checker, const Statement *statement) {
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

// --- Expressions ---
// Les fonctions *_result supposent les opérandes déjà analysés.

// Type attendu par une opération sur des nombres : float si type l'est, sinon int.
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
                                   "string, tableau ou dictionnaire", unary->right->type->name);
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

// Les deux côtés doivent avoir le type operand. Renvoie alors result.
static const Type *expect_operands(Checker *checker, const Expression *binary,
                            const Type *operand, const Type *result) {
    // Deux appels séparés, pour signaler les deux côtés s'ils sont faux.
    bool left_valid = expect_type(checker, binary->left, operand,
                                  DIAG_WRONG_OPERAND, binary->token);
    bool right_valid = expect_type(checker, binary->right, operand,
                                   DIAG_WRONG_OPERAND, binary->token);
    return left_valid && right_valid ? result : &type_unknown;
}

// x == nil ou x ~= nil. compared est le côté qui n'est pas écrit nil.
static const Type *nil_comparison_result(Checker *checker, const Expression *binary,
                                         Expression *compared) {
    // Tester deux fois la même variable est inutile, mais pas une erreur : on oublie
    // ici qu'on la sait déjà différente de nil.
    if (compared->kind == EXPRESSION_VARIABLE && compared->variable != NULL) {
        compared->type = compared->variable->type;
    }
    if (compared->type->kind == TYPE_UNKNOWN) {
        return &type_unknown;
    }
    if (compared->type->kind != TYPE_OPTIONAL && compared->type->kind != TYPE_ANY) {
        diagnostic_report_type(error_at(checker, compared->token), DIAG_WRONG_OPERAND,
                               token_text(binary->token), "type avec '?'",
                               compared->type->name);
        return &type_unknown;
    }
    return &type_bool;
}

// N'importe quel type, mais le même des deux côtés. Deux T? ne se comparent qu'à nil.
static const Type *equality_result(Checker *checker, const Expression *binary) {
    if (binary->right->kind == EXPRESSION_NIL) {
        return nil_comparison_result(checker, binary, binary->left);
    }
    if (binary->left->kind == EXPRESSION_NIL) {
        return nil_comparison_result(checker, binary, binary->right);
    }
    const Type *type = binary->left->type;
    if (type->kind == TYPE_ANY || binary->right->type->kind == TYPE_ANY) {
        return expect_operands(checker, binary, &type_any, &type_bool);
    }
    if (type->kind == TYPE_OPTIONAL) {
        type = type->element;
    }
    return expect_operands(checker, binary, type, &type_bool);
}

// Entre deux any, + peut concerner des int ou des float : le type du résultat est inconnu.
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
    // Le côté gauche décide du type attendu, sauf s'il n'est pas un nombre.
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
        return expect_operands(checker, binary, number, &type_bool);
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

// Comparaison contraire, ou TOKEN_ERROR si kind n'est pas une comparaison.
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

// not a == b se lit (not a) == b. Quand a == b a un sens, l'auteur voulait sûrement nier
// la comparaison : on le lui dit, plutôt que « bool attendu ».
static const Type *check_comparison_after_not(Checker *checker, Expression *binary) {
    Expression *negation = binary->left;
    Expression *left = negation->right;
    const Type *left_type = check_value(checker, left);
    const Type *right_type = check_value(checker, binary->right);

    TokenKind comparison = binary->token.kind;
    bool is_equality = comparison == TOKEN_EQUAL_EQUAL || comparison == TOKEN_NOT_EQUAL;
    bool comparable = left_type->kind == TYPE_INT || left_type->kind == TYPE_FLOAT ||
                      (left_type->kind == TYPE_STRING && is_equality);
    bool compares_any = is_equality && left_type->kind == TYPE_ANY;
    bool tests_nil = is_equality && left_type->kind == TYPE_OPTIONAL &&
                     right_type->kind == TYPE_NIL;
    if (tests_nil || compares_any || (same_type(left_type, right_type) && comparable)) {
        const char *opposite = token_kind_name(opposite_comparison(comparison));
        // Avec NaN, toute comparaison d'ordre est fausse : not (a < b) est vrai mais
        // a >= b ne l'est pas. Seuls == et ~= restent contraires pour des float.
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

static const Type *check_binary(Checker *checker, Expression *binary) {
    bool is_comparison = opposite_comparison(binary->token.kind) != TOKEN_ERROR;
    bool starts_with_not = binary->left->kind == EXPRESSION_UNARY &&
                           binary->left->token.kind == TOKEN_NOT;

    if (is_comparison && starts_with_not) {
        return check_comparison_after_not(checker, binary);
    }
    check_value(checker, binary->left);
    if (binary->token.kind == TOKEN_AND || binary->token.kind == TOKEN_OR) {
        // La droite n'est calculée que si la gauche est vraie (and) ou fausse (or).
        bool *before = save_not_nil(checker);
        learn_from(binary->left, binary->token.kind == TOKEN_AND);
        check_value(checker, binary->right);
        restore_not_nil(checker, before);
    } else {
        check_value(checker, binary->right);
    }
    return binary_result(checker, binary);
}

static const Type *check_variable(Checker *checker, Expression *expression) {
    expression->variable = find_variable(checker, expression->token);
    if (expression->variable == NULL) {
        report_unknown_variable(checker, expression->token);
        return &type_unknown;
    }
    const Variable *variable = expression->variable;
    return variable->is_not_nil ? variable->type->element : variable->type;
}

static const Type *check_value(Checker *checker, Expression *expression) {
    return check_value_as(checker, expression, NULL);
}

// Vérifie une expression dont on utilise la valeur, et note son type. expected est
// le type voulu, ou NULL : il ne sert qu'à comprendre une table. L'appelant doit
// encore appeler expect_type.
static const Type *check_value_as(Checker *checker, Expression *expression,
                                  const Type *expected) {
    const Type *type = &type_unknown;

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
    }

    if (type->kind == TYPE_NOTHING) {
        diagnostic_report_source(error_at(checker, expression->token),
                                 DIAG_NO_RESULT, token_text(expression->token));
        type = &type_unknown;
    }
    expression->type = type;
    return type;
}

// --- Instructions ---

static void check_block(Checker *checker, Statement *statement);

static void check_local(Checker *checker, Statement *statement) {
    const Type *type = NULL;
    if (statement->type != NULL) {
        type = resolve_type(checker, statement->type);
    }
    // La valeur avant la déclaration : dans local x = x + 1, le second x est l'ancien.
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
    declare_variable(checker, &statement->variable, statement->token, type);
    learn_value(&statement->variable, statement->value);
}

// Déclare une variable de pcall, si l'auteur l'a nommée.
static void declare_pcall_variable(Checker *checker, Variable *variable, const Type *type) {
    if (variable->name.length > 0) {
        check_variable_name(checker, variable->name);
        declare_variable(checker, variable, variable->name, type);
    }
}

// Le T? qui contient le résultat d'un pcall.
static const Type *pcall_result_type(Checker *checker, const Expression *call) {
    const Type *type = call->type;
    if (type->kind == TYPE_OPTIONAL || type->kind == TYPE_ANY || type->kind == TYPE_UNKNOWN) {
        return type;
    }
    // type est déjà résolu : personne ne le modifiera malgré la conversion.
    return types_new_optional(checker->types, (Type *)type, call->token);
}

// local ok, résultat, message = pcall(f, x), ou local ok, message = pcall(f, x) si f ne
// renvoie rien.
static void check_pcall(Checker *checker, Statement *statement) {
    checker->has_pcall = true;
    Expression *call = statement->value;
    Variable *ok = &statement->variable;
    Variable *result = &statement->pcall_result;
    Variable *message = &statement->pcall_message;

    const Type *type = check_call(checker, call);
    if (call->builtin != BUILTIN_NONE ||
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
    if (type->kind != TYPE_NOTHING) {
        declare_pcall_variable(checker, result, pcall_result_type(checker, call));
    }
    declare_pcall_variable(checker, message, &type_optional_string);
    if (result->name.length > 0 && result->type != type) { // Un T? peut rester nil.
        ok->not_nil_if_true = result;
    }
    ok->not_nil_if_false = message->name.length > 0 ? message : NULL;
}

// Un champ, une case de tableau ou une clé de dictionnaire.
static void check_assign_inside(Checker *checker, Statement *statement) {
    Expression *place = statement->place;
    const Type *type = check_value(checker, place);
    check_value_as(checker, statement->value, type);
    if (place->kind == EXPRESSION_FIELD) {
        expect_type(checker, statement->value, type, DIAG_WRONG_FIELD_VALUE, place->token);
    } else if (statement->value->kind != EXPRESSION_NIL && type->kind != TYPE_UNKNOWN) {
        // nil est permis : t[#t] = nil retire la dernière case, d[k] = nil retire k.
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
        report_unknown_variable(checker, statement->token);
        // Sans doute un local oublié : on déclare la variable, pour ne pas
        // signaler chacune de ses utilisations suivantes.
        declare_variable(checker, &statement->variable, statement->token,
                         &type_unknown);
        return;
    }
    statement->place->variable = variable;
    variable->is_assigned = true;
    if (variable->is_counter) {
        diagnostic_report_source(error_at(checker, statement->token),
                                 DIAG_COUNTER_ASSIGNED, token_text(statement->token));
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

// Vrai si tous les chemins du bloc passent par un return ou un error, ou aussi par un break
// si break_counts. Une boucle ne compte jamais : son corps peut ne pas être exécuté.
static bool always_leaves(const Statement *statement, bool break_counts) {
    for (; statement != NULL; statement = statement->next) {
        if (statement->kind == STATEMENT_RETURN || calls_error(statement) ||
            (statement->kind == STATEMENT_BREAK && break_counts)) {
            return true;
        }
        // Sans else, else_body est vide et ne quitte donc rien.
        if (statement->kind == STATEMENT_IF &&
            always_leaves(statement->body, break_counts) &&
            always_leaves(statement->else_body, break_counts)) {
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

    // Un côté qui finit par return ou break n'atteint pas la suite.
    if (always_leaves(statement->body, true)) {
        free(after_body);
    } else if (always_leaves(statement->else_body, true)) {
        restore_not_nil(checker, after_body);
    } else {
        merge_not_nil(checker, after_body);
    }
}

// Renvoie true si le corps contient un break de cette boucle. L'appelant doit avoir
// appelé forget_assigned : ce qu'on sait à l'entrée reste alors vrai à la sortie.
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
        learn_from(statement->value, false); // Seule façon de sortir de la boucle.
    }
}

static void check_bound(Checker *checker, const Statement *loop, Expression *bound) {
    check_value(checker, bound);
    expect_type(checker, bound, &type_int, DIAG_WRONG_BOUND, loop->token);
}

// Une variable donnée par la boucle à chaque tour, que son corps ne peut pas modifier.
static void declare_loop_variable(Checker *checker, Variable *variable, const Type *type) {
    check_variable_name(checker, variable->name);
    variable->is_counter = true;
    declare_variable(checker, variable, variable->name, type);
}

static void check_for(Checker *checker, Statement *statement) {
    // Avant de déclarer le compteur : les bornes ne le voient pas.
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

// table est le type de ce que l'on parcourt, first celui de la première variable.
static void check_each_body(Checker *checker, Statement *statement, const Type *table,
                            const Type *first) {
    forget_assigned(checker, statement->body);
    enter_block(checker);
    // Sans nom, personne ne peut la modifier : la table reste en vie toute la boucle.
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

// for clé, valeur in pairs(d), ou for indice, valeur in ipairs(t).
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
                                   wants_dictionary ? "dictionnaire" : "tableau", type->name);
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

static void check_return(Checker *checker, Statement *statement) {
    const Function *function = checker->function;
    SourceText function_name = token_text(function->name);

    if (statement->value != NULL) {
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

// --- Déclarations ---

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

static void check_structure(Checker *checker, const Structure *structure) {
    check_structure_name(checker, structure);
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

static void check_function_name(Checker *checker, const Function *function) {
    const Function *first = find_function(checker, function->name);

    if (find_builtin(function->name) != BUILTIN_NONE || first->module != function->module) {
        diagnostic_report_source(error_at(checker, function->name),
                                 DIAG_REDEFINED_BUILTIN, token_text(function->name));
    } else if (first != function) {
        diagnostic_report_duplicate(error_at(checker, function->name),
                                    DIAG_DUPLICATE_FUNCTION,
                                    token_text(function->name), first->name.line);
    }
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
    if (first->module != method->module) {
        diagnostic_report_source(error_at(checker, method->name), DIAG_PROVIDED_METHOD,
                                 token_text(method->name));
    } else if (first != method) {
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

static void check_extern_type(Checker *checker, const Type *type) {
    bool possible = is_c_type(type) || type->kind == TYPE_INT || type->kind == TYPE_FLOAT ||
                    type->kind == TYPE_BOOL || type->kind == TYPE_UNKNOWN;
    if (!possible) {
        diagnostic_report_source(error_at(checker, type->token), DIAG_NOT_A_C_TYPE,
                                 type_text(type));
    }
}

// Une fonction extern garde son nom dans l'exécutable : il ne doit être ni celui du
// vrai main, ni celui d'une fonction du runtime ou du programme.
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
        check_extern_type(checker, parameter->type);
        const Parameter *first = function->parameters;
        while (!same_name(first->name, parameter->name)) {
            first = first->next;
        }
        if (first != parameter) {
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

// Deux fichiers peuvent déclarer la même fonction C : il n'y en a qu'une dans
// l'exécutable, elle doit donc avoir partout les mêmes types.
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
    // Sans les guillemets. Le nom sera donné au linker.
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
        check_extern_type(checker, function->return_type);
    }
}

// Premier passage : tout ce que les appels ont besoin de connaître.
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
    }
    if (function->return_type != NULL) {
        resolve_type(checker, function->return_type);
    }
    checker->in_extern = false;
    if (function->receiver != NULL) {
        check_self(checker, function);
    }
    // Le prélude appelle le runtime : il a droit à tous les types.
    if (ast_is_extern(function) && !checker->module->is_prelude) {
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

// Rend visible result, la valeur renvoyée. Un paramètre du même nom serait caché.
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
    declare_variable(checker, &function->result, name, function->return_type);
}

static void check_contract(Checker *checker, const Contract *contract) {
    check_value(checker, contract->condition);
    expect_type(checker, contract->condition, &type_bool, DIAG_WRONG_CONDITION,
                contract->keyword);
}

// Avec les seuls paramètres visibles, avant le corps. Un contrat ne nous apprend rien sur
// nil dans la suite : --release le retire.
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

// Second passage.
static void check_body(Checker *checker, Function *function) {
    if (ast_is_extern(function)) {
        return;
    }
    checker->function = function;

    // Les paramètres sont dans le même bloc que le corps : un local ne peut
    // donc pas reprendre leur nom.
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

    if (function->return_type != NULL && !always_leaves(function->body, false)) {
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
                find_method(checker, method->receiver, method->name) != method) {
                diagnostic_report_source(error_at(checker, import->name),
                                         DIAG_METHOD_CONFLICT, token_text(method->name));
            }
        }
    }
}

// Les signatures d'abord : une fonction peut être appelée avant sa définition.
static void check_declarations(Checker *checker, const Module *module) {
    check_imports(checker);
    for (const Structure *structure = module->structures; structure != NULL;
         structure = structure->next) {
        check_structure(checker, structure);
    }
    for (Function *function = module->functions; function != NULL;
         function = function->next) {
        check_signature(checker, function);
    }
}

static void check_bodies(Checker *checker, const Module *module) {
    checker->variables = NULL; // Ceux du module précédent ne sont pas visibles ici.
    checker->in_global = true;
    for (Statement *global = module->globals; global != NULL; global = global->next) {
        if (global->kind == STATEMENT_PCALL) {
            diagnostic_report_source(error_at(checker, global->token), DIAG_PCALL_OUTSIDE,
                                     token_text(global->token));
            // Connues mais fautives : leurs utilisations ne donneront pas d'autre erreur.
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
        check_body(checker, function);
    }
}

bool checker_check(Diagnostics *diagnostics, Program *program, bool must_run) {
    Checker checker = {.diagnostics = diagnostics, .modules = program->modules,
                       .types = &program->types};

    for (const Module *module = program->modules; module != NULL; module = module->next) {
        checker.module = module;
        diagnostics->file = module->file;
        check_declarations(&checker, module);
    }
    check_main(&checker, must_run); // Le fichier principal est le dernier.
    for (const Module *module = program->modules; module != NULL; module = module->next) {
        checker.module = module;
        diagnostics->file = module->file;
        check_bodies(&checker, module);
    }
    program->has_pcall = checker.has_pcall;
    return diagnostics->count == 0;
}
