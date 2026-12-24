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

#include <string.h>

typedef struct {
    Diagnostics *diagnostics;
    Function *functions;  // Fonctions du programme.
    Function *function;   // Fonction dont on vérifie le corps.
    Variable *variables;  // Variables visibles, la plus récente en premier.
    int block_depth;
    int loop_depth;       // Nombre de boucles autour de l'instruction.
} Checker;

static SourcePosition error_at(const Checker *checker, Token token) {
    return (SourcePosition){checker->diagnostics, token.line, token.column};
}

static bool same_name(Token a, Token b) {
    return a.length == b.length && memcmp(a.start, b.start, a.length) == 0;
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
    if (suggestion->wanted.length > MAX_SUGGESTION_LENGTH ||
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

static Function *find_function(const Checker *checker, Token name) {
    for (Function *function = checker->functions; function != NULL;
         function = function->next) {
        if (same_name(function->name, name)) {
            return function;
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

// Remplace un type écrit dans le source par ce qu'il désigne. Renvoie ce type.
static const Type *resolve_type(Checker *checker, Type *type) {
    static const struct {
        Token name;
        TypeKind kind;
    } known_types[] = {
        {{.start = "int", .length = 3}, TYPE_INT},
        {{.start = "float", .length = 5}, TYPE_FLOAT},
        {{.start = "bool", .length = 4}, TYPE_BOOL},
        {{.start = "string", .length = 6}, TYPE_STRING},
    };
    Suggestion suggestion = start_suggestion(type->token);

    for (size_t i = 0; i < sizeof(known_types) / sizeof(known_types[0]); i++) {
        if (same_name(known_types[i].name, type->token)) {
            type->kind = known_types[i].kind;
            return type;
        }
        consider_name(&suggestion, known_types[i].name);
    }
    diagnostic_report_unknown(error_at(checker, type->token), DIAG_UNKNOWN_TYPE,
                              token_text(type->token), token_text(suggestion.best));
    type->kind = TYPE_UNKNOWN;
    return type;
}

// Vérifie le type d'une expression déjà analysée. kind et subject disent à quoi
// elle sert : opérande de '+', argument de 'f'... Renvoie false si le type est
// faux, ou inconnu à cause d'une erreur déjà signalée.
static bool expect_type(Checker *checker, const Expression *value, const Type *expected,
                        DiagnosticKind kind, Token subject) {
    if (value->type->kind == TYPE_UNKNOWN || expected->kind == TYPE_UNKNOWN) {
        return false;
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

static void report_unknown_function(Checker *checker, Token name) {
    Suggestion suggestion = start_suggestion(name);
    for (const Function *function = checker->functions; function != NULL;
         function = function->next) {
        consider_name(&suggestion, function->name);
    }
    for (size_t i = 0; i < builtin_count; i++) {
        consider_name(&suggestion, builtin_names[i].name);
    }
    diagnostic_report_unknown(error_at(checker, name), DIAG_UNKNOWN_FUNCTION,
                              token_text(name), token_text(suggestion.best));
}

// Renvoie false si l'appel n'a pas expected arguments. Inutile alors de comparer
// les types : on ne sait pas quel argument manque.
static bool expect_argument_count(Checker *checker, const Expression *call,
                                  int expected) {
    int count = 0;
    for (const Expression *argument = call->arguments; argument != NULL;
         argument = argument->next) {
        count++;
    }
    if (count != expected) {
        diagnostic_report_argument_count(error_at(checker, call->token),
                                         token_text(call->token), expected, count);
        return false;
    }
    return true;
}

static void check_arguments(Checker *checker, const Expression *call,
                            const Function *function) {
    int parameter_count = 0;
    for (const Parameter *parameter = function->parameters; parameter != NULL;
         parameter = parameter->next) {
        parameter_count++;
    }
    if (!expect_argument_count(checker, call, parameter_count)) {
        return;
    }

    const Expression *argument = call->arguments;
    const Parameter *parameter = function->parameters;
    while (argument != NULL) {
        expect_type(checker, argument, parameter->variable.type,
                    DIAG_WRONG_ARGUMENT, call->token);
        argument = argument->next;
        parameter = parameter->next;
    }
}

// Les fonctions fournies ont toutes un seul argument.
static const Type *check_builtin_call(Checker *checker, const Expression *call) {
    bool valid = expect_argument_count(checker, call, 1);
    const Expression *argument = call->arguments;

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
        if (valid && argument->type->kind == TYPE_STRING) {
            diagnostic_report_type(error_at(checker, argument->token),
                                   DIAG_WRONG_ARGUMENT, token_text(call->token),
                                   "int, float ou bool", argument->type->name);
        }
        return &type_string;
    case BUILTIN_PRINT: // Accepte tous les types.
    case BUILTIN_NONE:
        break;
    }
    return &type_nothing;
}

// Peut renvoyer TYPE_NOTHING : c'est permis quand l'appel sert d'instruction.
static const Type *check_call(Checker *checker, Expression *call) {
    for (Expression *argument = call->arguments; argument != NULL;
         argument = argument->next) {
        check_value(checker, argument);
    }

    call->builtin = find_builtin(call->token);
    if (call->builtin != BUILTIN_NONE) {
        call->type = check_builtin_call(checker, call);
        return call->type;
    }
    const Function *function = find_function(checker, call->token);
    if (function == NULL) {
        report_unknown_function(checker, call->token);
        call->type = &type_unknown;
    } else {
        check_arguments(checker, call, function);
        call->type = function->return_type != NULL ? function->return_type : &type_nothing;
    }
    return call->type;
}

// --- Expressions ---
// Les fonctions *_result supposent les opérandes déjà analysés.

// Type attendu par une opération sur des nombres : float si type l'est, sinon int.
static const Type *number_type(const Type *type) {
    return type->kind == TYPE_FLOAT ? &type_float : &type_int;
}

static const Type *unary_result(Checker *checker, const Expression *unary) {
    if (unary->token.kind == TOKEN_HASH) {
        expect_type(checker, unary->right, &type_string, DIAG_WRONG_OPERAND, unary->token);
        return &type_int;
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

static const Type *binary_result(Checker *checker, const Expression *binary) {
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
        // N'importe quel type, mais le même des deux côtés.
        return expect_operands(checker, binary, binary->left->type, &type_bool);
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
    if (left_type == right_type && comparable) {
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
    check_value(checker, binary->right);
    return binary_result(checker, binary);
}

static const Type *check_variable(Checker *checker, Expression *expression) {
    expression->variable = find_variable(checker, expression->token);
    if (expression->variable == NULL) {
        report_unknown_variable(checker, expression->token);
        return &type_unknown;
    }
    return expression->variable->type;
}

// Vérifie une expression dont on utilise la valeur, et note son type.
static const Type *check_value(Checker *checker, Expression *expression) {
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
    // La valeur d'abord : dans local x = x + 1, le second x est l'ancien.
    const Type *type = check_value(checker, statement->value);

    if (statement->type != NULL) {
        type = resolve_type(checker, statement->type);
        expect_type(checker, statement->value, type, DIAG_WRONG_VALUE,
                    statement->token);
    }
    check_variable_name(checker, statement->token);
    declare_variable(checker, &statement->variable, statement->token, type);
}

static void check_assign(Checker *checker, Statement *statement) {
    check_value(checker, statement->value);
    statement->target = find_variable(checker, statement->token);

    if (statement->target == NULL) {
        report_unknown_variable(checker, statement->token);
        // Sans doute un local oublié : on déclare la variable, pour ne pas
        // signaler chacune de ses utilisations suivantes.
        declare_variable(checker, &statement->variable, statement->token,
                         &type_unknown);
        return;
    }
    statement->target->is_assigned = true;
    if (statement->target->is_counter) {
        diagnostic_report_source(error_at(checker, statement->token),
                                 DIAG_COUNTER_ASSIGNED, token_text(statement->token));
        return;
    }
    expect_type(checker, statement->value, statement->target->type,
                DIAG_WRONG_VALUE, statement->token);
}

static void check_condition(Checker *checker, Statement *statement) {
    check_value(checker, statement->value);
    expect_type(checker, statement->value, &type_bool, DIAG_WRONG_CONDITION,
                statement->token);
}

static void check_loop_body(Checker *checker, Statement *body) {
    checker->loop_depth++;
    check_block(checker, body);
    checker->loop_depth--;
}

static void check_bound(Checker *checker, const Statement *loop, Expression *bound) {
    check_value(checker, bound);
    expect_type(checker, bound, &type_int, DIAG_WRONG_BOUND, loop->token);
}

static void check_for(Checker *checker, Statement *statement) {
    // Avant de déclarer le compteur : les bornes ne le voient pas.
    check_bound(checker, statement, statement->value);
    check_bound(checker, statement, statement->limit);
    if (statement->step != NULL) {
        check_bound(checker, statement, statement->step);
    }

    enter_block(checker);
    check_variable_name(checker, statement->token);
    statement->variable.is_counter = true;
    declare_variable(checker, &statement->variable, statement->token, &type_int);
    check_loop_body(checker, statement->body);
    leave_block(checker);
}

static void check_break(Checker *checker, const Statement *statement) {
    if (checker->loop_depth == 0) {
        diagnostic_report_source(error_at(checker, statement->token),
                                 DIAG_BREAK_OUTSIDE_LOOP, token_text(statement->token));
    }
}

static void check_return(Checker *checker, Statement *statement) {
    const Function *function = checker->function;
    SourceText function_name = token_text(function->name);

    if (statement->value != NULL) {
        check_value(checker, statement->value);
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
    case STATEMENT_ASSIGN:
        check_assign(checker, statement);
        break;
    case STATEMENT_CALL:
        check_call(checker, statement->value);
        break;
    case STATEMENT_IF:
        check_condition(checker, statement);
        check_block(checker, statement->body);
        check_block(checker, statement->else_body);
        break;
    case STATEMENT_WHILE:
        check_condition(checker, statement);
        check_loop_body(checker, statement->body);
        break;
    case STATEMENT_FOR:
        check_for(checker, statement);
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

// Vrai si tous les chemins du bloc passent par un return. Une boucle ne
// compte jamais : son corps peut ne pas être exécuté du tout.
static bool always_returns(const Statement *statement) {
    for (; statement != NULL; statement = statement->next) {
        if (statement->kind == STATEMENT_RETURN) {
            return true;
        }
        // Sans else, else_body est vide et ne renvoie donc rien.
        if (statement->kind == STATEMENT_IF && always_returns(statement->body) &&
            always_returns(statement->else_body)) {
            return true;
        }
    }
    return false;
}

// --- Fonctions ---

static void check_function_name(Checker *checker, const Function *function) {
    const Function *first = find_function(checker, function->name);

    if (find_builtin(function->name) != BUILTIN_NONE) {
        diagnostic_report_source(error_at(checker, function->name),
                                 DIAG_REDEFINED_BUILTIN, token_text(function->name));
    } else if (first != function) {
        diagnostic_report_duplicate(error_at(checker, function->name),
                                    DIAG_DUPLICATE_FUNCTION,
                                    token_text(function->name), first->name.line);
    }
}

// Premier passage : tout ce que les appels ont besoin de connaître.
static void check_signature(Checker *checker, Function *function) {
    check_function_name(checker, function);

    for (Parameter *parameter = function->parameters; parameter != NULL;
         parameter = parameter->next) {
        parameter->variable.type = resolve_type(checker, parameter->type);
    }
    if (function->return_type != NULL) {
        resolve_type(checker, function->return_type);
    }
}

static void check_main(Checker *checker) {
    const Token main_name = {.start = "main", .length = 4, .line = 1, .column = 1};
    const Function *function = find_function(checker, main_name);

    if (function == NULL) {
        diagnostic_report_source(error_at(checker, main_name), DIAG_MISSING_MAIN,
                                 token_text(main_name));
    } else if (function->parameters != NULL || function->return_type != NULL) {
        diagnostic_report_source(error_at(checker, function->name),
                                 DIAG_WRONG_MAIN, token_text(function->name));
    }
}

// Second passage.
static void check_body(Checker *checker, Function *function) {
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
    for (Statement *statement = function->body; statement != NULL;
         statement = statement->next) {
        check_statement(checker, statement);
    }
    leave_block(checker);

    if (function->return_type != NULL && !always_returns(function->body)) {
        diagnostic_report_source(error_at(checker, function->name),
                                 DIAG_MISSING_RETURN, token_text(function->name));
    }
}

bool checker_check(Diagnostics *diagnostics, Program *program) {
    Checker checker = {.diagnostics = diagnostics, .functions = program->functions};

    for (Function *function = program->functions; function != NULL;
         function = function->next) {
        check_signature(&checker, function);
    }
    check_main(&checker);
    for (Function *function = program->functions; function != NULL;
         function = function->next) {
        check_body(&checker, function);
    }
    return diagnostics->count == 0;
}
